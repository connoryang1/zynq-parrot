This file summarizes the measured results of the per-task retained-line experiment: native RTL simulation of the mechanism, and FPGA/Linux application measurements on the routed candidate. It separates mechanism evidence (simulation) from complete-application evidence (board) and records exact identities, so each number can be traced to its raw log.

# Current best (board, image r38f, kernel k69 with a FUTEX_WAIT code trigger, 2026-12-06)

k69 is k68 plus one change in `arch/riscv/kernel/entry.S` (`kernel/k69-vs-k68.patch`): a replay-mode task's FUTEX_WAIT syscall entry also fires the hardware-recorded code table (`csrw 0x5c0`). Before k69, only FUTEX_WAKE fired it. The data slot still fires on FUTEX_WAKE and at the switch. The image (r38f) and benchmark are unchanged from the section below.

| session | `+kl` 12/12 replay | cold | warm 1/1 (same boot) | gap closed | per-repeat outliers |
|---|---|---|---|---|---|
| board-r38f-k69 | 99.7k (3.29x, net 4.88x) | 327.8k | 48.9k | 82% | 0/8 |
| board-r38f-k69b | 99.4k (3.31x) | 329.0k | 52.3k | 83% | 0/8 |
| board-r38f-k69-mlog (r38f + `BP_MISS_LOG`) | 98.6k (3.39x) | 333.8k | 48.7k | 83% | 0/8 |

fg_lat (one switch-in plus the request) is 44.2–44.4k. Against k68 in the same kernel family (112.7k, warm 50.8k, 78% closed), k69 removes ~13k per round, 18% of what was left to warm. The warm reference depends on the kernel build: 48.7–52.3k on k67–k69 against 58.5–62.3k on k63/k64. Gap-closed figures therefore use the warm round from the same boot.

**Why it helps (miss log, `board-r38f-mlog` vs `board-r38f-k69-mlog`).** The handoff takes one of three shapes. (A) The wake preempts the waker inside FUTEX_WAKE. (A′) The partner is woken, but the waker continues and blocks in FUTEX_WAIT. (B) The partner was already runnable, so the switch happens at the waker's FUTEX_WAIT. Under k63/k64 the FUTEX_WAIT path was never learned or replayed: A took 39–40k from the background yield to the foreground request, A′ ~57k and B 50–52k. Under k69, B matches A (38k against 38–42k) and A′ drops to 47–48.5k.

**Remaining gap to warm (k69, per round, ~51k).** These pieces are estimated from the phase stamps and fg/bg latencies of `board-r38f-k69`:
- Wake path, ~23k (+11.6k per direction). Trap entry, `futex_wake` and `try_to_wake_up` run right after the thrash. The trigger fires at trap entry, so replay has no lead time over the core.
- `sdrain` data wait at the switch, ~14k (+6.9k per direction). This is refill bandwidth, as before.
- The A′ handoff, ~7k. After the FUTEX_WAIT trigger, wait-path and scheduler lines (`futex_wait_setup`, `get_futex_key`, `rcu_qs`, `__pick_eevdf`, `update_load_avg`) still miss one at a time over ~11k cycles. That is the time to stream the single shared code table, whose FUTEX_WAKE-path lines replay first. Splitting the table into two 256-entry per-path halves (image r39 with kernel k71, 2026-12-06) made things worse on the board: 122–131k per round, because a half no longer holds the whole wake path (25–34k wake, 53–91 I misses, against 20.6k and 26 on k69). A 2 x 512 table (r40, where each half covers the wake path again) is still slower than the shared table on the same image: 111.7–112.5k against 103.0k with k69. Preempting the wake-path replay at FUTEX_WAIT costs more than it recovers, so this ~7k is treated as a limit of the single-table design.
- User code outside both latencies, ~7k. This is the code after each side's sled and before its yield stamp. It is a benchmark cost rather than a switch cost.
- tosw, ret and work net ~1k.

**Code vs data split (board, r38f + k72, `board-r38f-k72-nocode`).** k72 is k69 with every code trigger (`csrw 0x5c0`) replaced by a nop, so only data replay runs. 12/12 sdrain+kl goes 334.1k cold → 203.7k (1.64x) and, on a repeat boot (`-b`), 333.5k → 202.2k (1.65x), against 51.3–51.4k warm in the same boot: 46–47% of the gap closed, versus 82% with code replay (k69, 98.6–100.3k). The wake phase stays at 61.6k with 253 I misses per handoff (k69: ~21k with ~26). Data replay and code replay each recover about half of the cold−warm gap (~130k and ~104k per round), and neither alone gets past 1.7x.

**User code (board, r38f + k69, `board-r38f-k69-uc`, benchmark `+uc<KiB>`).** The code table records only kernel code. With 8 or 16 KiB of jump-chained user code per thread, 12/12 replay rises from 102.6k to 160.8k and 215.0k (2.44x and 2.07x), and every user line misses (~225 cycles each). The 1/1 warm round with that code is 133.9k and 258.6k, because the threads' code plus the kernel path exceed the 32 KiB I-cache. Per-thread code replay is therefore the next design step for realistic workloads.

**Static kernel-way I-cache partition baseline (board, r42b, BP `62954f677` `BP_ICACHE_KWAYS`, kernel range = kernel text 0x80200000–MiB 2059).** Demand fills of kernel-text lines may use only K of the 8 I-cache ways and all other lines only the rest, so user-mode thrash cannot evict kernel code. K=6 (FPGA `db29027a8`, 50,476 LUTs, WNS +0.233): thrashed round with no replay 255–257k (vs ~334k unpartitioned); with code+data replay (k69) 118.9k, data-only replay (k72) 122.2k; warm 1/1 78.6–87.1k. K=4 (FPGA `29b519851`, 50,400 LUTs, WNS +0.190): no replay ~318–322k; k69 116.4–118.5k; k72 181.3–189.8k; warm 153.7–164.9k. Unpartitioned r38f + k69 replay reaches 99–103k with warm ~50k, so a static partition is worse than replay at both sizes: K=6 protects the wake path's code but squeezes user code into two ways (+28–36k on every warm round), and K=4 is too small for the kernel's own path. Partitioning also does nothing for data, which is half the cold cost.

**Per-thread user-code replay (board, image UCODE: BP `be154428d` `BP_REPLAY_HWREC_UCODE`, FPGA `cb685b2c0`, 50,493 LUTs 94.9%, WNS +0.004; kernel k69; sessions `board-ucode-k69`, `-k69b`, two boots).** Each of the two threads' D-slot triggers also replays a 256-line I range that the core learns from that thread's own user-mode misses; the kernel-code table keeps 512 entries. 12/12 thrashed rounds with replay: no user code 106.0–106.5k (r38f + k69: 102.6k), 8 KiB per thread 113.5–114.4k (was 160.8k), 16 KiB 120.1–121.8k (was 215.0k). The 1/1 warm rounds with the same code are 132.6–137.5k and 260.4–263.4k, because two threads' code plus the kernel path exceed the 32 KiB I-cache even without thrashing, so thrashed + replay now beats the unthrashed round by 1.2x (8 KiB) and 2.2x (16 KiB). The image costs ~3.5k (3%) on the no-user-code round, and its timing margin is nearly zero.

**Transparent trap-inferred replay on Linux (board, image TRAPCTX: BP `b4c418b33` `BP_REPLAY_TRAPCTX` on UCODE, FPGA `3de9a273e`, 51,087 LUTs 96.0%, WNS +0.026; kernel k69 with no replay syscalls (`base` policy); sessions `board-trapctx-k69`, `-k69b`; reference `board-ucode-ref-k69` on the UCODE image).** The core infers the call boundary from the U-mode ecall and the sret, and the caller from `sscratch`, so the kernel issues no replay CSR writes. 12/12 thrashed rounds: 206–218k against 333–338k without it (1.6x); with 8 KiB of user code per thread, 245–254k against 392k. The kernel's data replay works (wake-phase D misses 119 → 17) and its code replay works partly (I misses 253 → 147), but only one of the two threads' user footprint is replayed: the background's work drops 40.7k → 3.1k, while the foreground's keeps 194–196 D misses (48k) and, with user code, its 129 I misses. An interrupt-return fix (BP `7759263df`, image `trapctx-irq-r1`, 50,614 LUTs, WNS +0.389; `board-trapctx-irq-k69{,b}`) left this unchanged (222–226k). The cause is a stale slot, not preemption (Dromajo replay of the benchmark's kernel calls through a trigger emulator): the foreground thread lives across runs while each run reallocates its buffer, so its slot keeps the first run's pages, whereas each background thread is new and learns afresh. Fix (sim only so far, BP `f09a3328a`, FPGA branch `7ef3e1f1b` not yet routed): an address-specific `sfence.vma` marks the running task stale and its next switch-in relearns its user slot, and a count-0 replay config now always applies (it was dropped while the slot replayed); `hwrec_trapctx` with a mid-run buffer move goes from 14.2k to 1.3k per learned turn (cold 12.7k, warm 0.5k). Software-triggered k69 replay on the UCODE image is 106.8k and warm is ~50k, so this mode closes about 43% of the cold-to-warm gap. On the TRAPCTX image, k69's software cases are slower (134–147k) because their kernel code replay is weaker after the transparent cases in the same boot; the cause is not yet isolated.

**Limitations (in addition to those below).**
- *Code triggers are futex-specific.* `entry.S` fires the code table only on FUTEX_WAKE and FUTEX_WAIT. Switches through other syscalls (pipes, sockets, `epoll_wait`, `nanosleep`) or through timer preemption get data replay at the switch but cold kernel code. On the board, with r38f + k69 and 12/12 thrashed handoffs: a blocking-pipe handoff reaches 1.40x and closes 34% of the gap (`board-r38f-k69-pipe`). A `sched_yield` handoff, with no futex and no wakeup, goes 227.9k → 125.6k against 23.9k warm: 1.81x, 50% closed, 5.3x warm (`board-r38f-k69-yield`). The futex control on the same boot reaches 3.18x and 80%. Firing the code table on every syscall (k70) lifts the pipe case to 2.52x / 72%, but drops futex to 1.69x / 49%, because the one table is learned once per boot from whichever path comes first. Learned from yield first (k70, `board-r38f-k70-yield`), the yield handoff reaches 219.6k → 74.4k (2.95x, 74% of the gap to 24.3k warm) while futex in the same boot drops to 1.76x. Each switch path reaches 72–83% when the table holds that path, so the limit is one learned path per boot, not the switch type.
- *One shared code table.* Every trigger replays it in learned order, so a path learned later waits behind the others. Per-path partitions (2 x 256 and 2 x 512) were tried, and both were slower (see above). The 2 x 512 retest after fixing the code/data ordering bug was still slower on the board: 110.4–112.8k against 100.3k for the k69 control on the same image (r41c).

# Previous best (board, image r38f, hardware-recorded footprints, kernel k63, 2026-12-05)

Image r38f is r38c with the learning-filter fixes below. It is FPGA `fpga/replay-lane12-dsilent-20261205` at `28f3016ea` with BP `c9310453d` (`replay/hwrec-dsilent-20261205`): 12 D and 12 I replay lanes, 50,391 LUTs (94.7%), 105 BRAM tiles (75%), WNS +0.077 ns. The kernel (k63) only fires triggers. Benchmark: 12/12 KiB ping-pong, `sdrain` policy, every turn thrashing L1 I, L1 D and L2. Route log: `/home/coyang/fpga-logs-replay-lane12-dsilent-r38f-20261205/20261205T201409Z-28f3016ea/`.

| session | `+kl` 12/12 | `+kd` 12/12 | `+kl` 8/8 | `+kl` 4/4 | code table |
|---|---|---|---|---|---|
| board-r38f-k63 | 112.4k (2.96x) | 116.1k (2.88x) | 110.6k | 101.5k | 381 lines |
| board-r38f-k63b | 115.7k (2.93x) | 113.2k (3.01x) | 109.9k | 104.7k | 384 lines |
| board-r38f-k63c | 111.7k (3.01x) | 112.0k (2.96x) | 113.2k | 103.2k | 381 lines |
| board-r38f-k64-rep (7 × `+kl` 12/12, k64) | 116.2k (2.87x) | | | | 382 lines |

All 12/12 rounds fall in 111.7–116.2k (2.87–3.01x e2e, 3.88–4.26x net, fg_lat 50.7–53.4k). The warm 1/1 round in these sessions is 61.1–62.2k and cold is 331–341k, so r38f closes **~81%** of the cold-to-warm gap.

**Learning is now robust per repeat.** Each benchmark repeat forks fresh tasks that learn from scratch. `tools/replayfp_outliers.py` flags any enabled half-round whose work phase exceeds twice its case median. r38c and r38e each had 3 of 28 outliers in the 7-case repeat session (one 4 KiB page missing, work 6.6–21.8k instead of ~1.9k), all in the first replay cell of a benchmark process. r38f has **0 of 28**, and 1 of 100 over all four sessions, a mild 3.7k against a 1.7k median that is not a lost page.

The cause was the learning filters' 2-bit epoch. It advanced on every learn of a slot, wrapped every three learns, and the filters were never cleared. A freshly forked task that got a physical page its slot had recorded three learns earlier saw that page as already recorded. Sim test `hwrec_dwrap` (one slot learns pages P0, P1, P2, P0, P1) admits 0 lines on the fourth and fifth learns on r38e and 64 on every learn on r38f. r38f clears a slot's filter region on each relearn, 8K idle write cycles before the slot learns again. The filters are also 2-way set associative with a 7-bit line tag (r38e). That fixes a separate hash-alias loss reproduced in sim (`hwrec_dalias`), but it did not change the board outliers.

**Remaining gap to warm (per half-round, warm → r38f).** About 26k per half-round, ~52k per round:
- wake: ~12k → 20.6–21.3k
- sw: ~1.5k → 8.1–8.4k (the `sdrain` wait)
- ret: ~2.6k → 3.8–4.7k
- tosw: ~11k → 5.2–12.5k. The spread is a sampling artifact: phases are averaged only over rounds whose kernel stamps line up ("matched", usually 14–17 of 48). Cells where more rounds match (24–41) add slower rounds and report ~20k, and the no-replay base case shows the same split (13.6k vs 22–25k). The whole-round times, which do not depend on matching, spread only 111.7–116.2k.
- work: at warm

**Limitations.**
- *The waker's path before its first trigger starts cold* (~+9k per half-round). The benchmark thrashes all caches right before FUTEX_WAKE, and the earliest trigger is trap entry. Trigger-driven replay cannot cover code that runs before the trigger, so this gap is structural under an always-thrash workload.
- *The `sdrain` switch wait* (~+6.7k per half-round) is the cost of refilling the ~225 data lines at the board's replay bandwidth (~30 cycles per line), and moving it does not remove it. A drain cutoff (k64 `+dl`, 1.5k–6k cycles) moves the misses into the work phase. Triggering the data replay at the partner's wake for lead time (k68: wake trigger plus a switch-time retrigger) cuts the switch phase from 8.2k to 3.1k, but the waker's tosw grows from 7.1k to 12.6k as the replay competes with it, and the round ties (111.9k vs 112.7k, `board-r38f-k68`). Closing this part of the gap needs more refill bandwidth (more lanes or a wider install), which the xc7z020 cannot fit next to 12 lanes.
- *Device limits.* 12 lanes use 94.7% of LUTs and 75% of BRAM. In sim, bandwidth is not the limit at Linux footprint sizes.
- *Slot assignment is fixed for two tasks* (parent 0/2, child 1/3). More than two tasks per core need a slot policy (P1-slots).
- *A published table is never relearned* within a task's lifetime. A phase change in a long-lived task keeps the old footprint.
- *The I-side filter has the same 2-bit epoch wrap* and no scrub. Code lines are re-touched on every learn, which rewrites their entries, and the code table was 381–384 lines on every boot. This is untested in a directed test (S-iwrap).

# Previous best (board, image r38c, hardware-recorded footprints, kernel k63, 2026-12-05)

Image r38c records the replay tables in hardware (HWREC); software no longer measures or installs any footprint. It is FPGA `fpga/replay-lane12-dsilent-20261205` with BP `5a6313c9d` (`replay/hwrec-dsilent-20261205`): 12 D and 12 I replay lanes, 50,223 LUTs (94.4%), 77 BRAM tiles, WNS +0.097 ns. The kernel (k63, `k63-hwcap.nbf`) only fires triggers. The core learns the 512-entry code table and four data slots on its own, then replays them at each trigger. Benchmark: 12/12 KiB ping-pong, `sdrain` policy, every turn thrashing L1 I, L1 D and L2.

| session | `+kl` 12/12 | `+kd` 12/12 | `+kl` 8/8 | `+kl` 4/4 | code table |
|---|---|---|---|---|---|
| board-r38c-k63 | 112.5k (2.99x) | 113.4k (2.94x) | 110.7k | 110.4k | 381 lines |
| board-r38c-k63b | 113.1k (2.94x) | 114.8k (2.90x) | 110.6k | 103.8k | 381 lines |
| board-r38c-k63c | 114.6k (2.89x) | 113.5k (2.94x) | 108.6k | 108.7k | 378 lines |

All six 12/12 rounds fall in 112.5–114.8k, against a cold round of 332–337k. That is 2.89–2.99x e2e, 3.95–4.15x net, and fg_lat 50.9–53.1k (3.05–3.20x). The request work phase is 3.4–3.6k against 82–83k cold (23–24x). This is the best and tightest board result so far: r24, with software-measured tables, gave 116–117k, and the most recent software headline was 114–117k. Each row is an average of four repeats. Each repeat forks fresh tasks that learn from scratch, and per-repeat data shows some of them learned a bad table (see Limitations).

**How the tables are learned (r37b + r38c).** A slot learns over four of its own windows while it is not yet replaying. It records a line only on its second sighting. The first window only marks lines; one-off lines never get in. Recording stops at the slot's cap. A code window that would fill the table is discarded and learning restarts. Single-window learning was unreliable:
- r36 filled the code table to 512 on every boot (151–162k).
- r37b fixed the code side; the code table was 383–384 lines on 5 of 5 boots. One boot's data slot still learned a bad window (work phase 19.0k, 136.6k round).
- r38c adds the same rule for the data slots. Its first-sighting filters are block RAM, 16K entries per slot. r38's shared 16K×4 LUT-RAM filters did not place on the xc7z020. r38b's 4K versions let one slot's eviction stream erase another's marks in sim.

**Gap to warm.** The warm 1/1 round in these sessions is 60.9–62.1k. r38c's 12/12 round closes **81–82%** of the cold-to-warm gap. Per half-round, the phases (warm → r38c) are:
- wake: 11.2–12.6k → 20.6–22.3k
- tosw: 10.6–13.2k → 5.3–13.2k (bimodal across sessions)
- sw: 1.4–1.5k → 8.1–9.0k
- ret: 2.5–2.7k → 4.5–4.8k
- work: at warm

**Limitations.**
- *The waker's path before its first trigger starts cold.* The benchmark thrashes all caches right before FUTEX_WAKE, and the earliest trigger is trap entry. The wake phase still takes ~21–27 I and 11–14 D misses and costs ~+9.5k per half-round over warm. Trigger-driven replay cannot cover code that runs before the trigger. This gap is structural under an always-thrash workload.
- *The `sdrain` switch wait (+6.7k per half-round).* The scheduler waits for the replay to drain at the switch, with ~1–3 misses left. Draining only the code prefix and letting data finish under demand is untested (K-cdrain).
- *Device limits.* 12 lanes use 94% of LUTs. In sim, bandwidth is not the limit at Linux footprint sizes (12 lanes: 94.9–99.3% of a 16-lane or wide-fill model).
- *Slot assignment is fixed for two tasks* (parent 0/2, child 1/3). More than two tasks per core need a slot policy (P1-slots).
- *About 10% of fresh data-slot learns lose one page.* In the later sessions `board-r38c-k64-dl` and `-rep`, 3 of 28 per-repeat 12/12 measurements, and every repeat of one case, had a data table missing 54–66 lines (one 4 KiB page). Their work phase was 6.6–18.4k instead of ~1.9k, which raises that round by up to ~33k. The cause turned out to be the filter epoch wrap, fixed in r38f (above).

# Previous best (board, image r24, software-measured tables, kernel k55 `+kl`, 2026-12-02)

Image r24 = 12 D and 12 I replay lanes with 12 outstanding replay reads (FPGA `d664cac31`, BP `d45e3a9da`; 50,162 LUTs = 94.3%, WNS +0.024 ns). Same kernel and code table as below (`k55-entry-fresh.nbf`). At 12/12 KiB ping-pong with every turn thrashing L1 I, L1 D and L2, the replayed round is **117.2k / 116.0k** in two independent sessions (`board-r24-k55`, `board-r24-k55b`), against ~330k cold: **2.82–2.84x e2e, 3.79–3.84x net**, fg_lat 59.6–59.9k (2.69–2.71x). 8/8: 2.54–2.57x; 4/4: 2.35–2.44x; `+kd` 12/12: 126.1–126.4k (2.62–2.66x, fg_lat 57.0–59.2k). No-replay thrash control: 1.00x. All six cases ran in both sessions with no freeze or oops.

**What made 12 lanes stable.** The earlier 12-lane images (r20, r21) froze in all three sessions. The freeze word showed the I-cache UCE stuck in `e_read_wait` with a replay reply at the head of its return queue that matched no valid, issued prefetch slot. Such an orphan reply was never dequeued, so it blocked every later fill (head-of-line deadlock). BP `d45e3a9da` dequeues and drops orphan replies. Where the orphans come from is still unknown; the drain removes the deadlock, not the cause. Simulation never produced one (0 `UCE_ORPHAN` events across the gate).

**Gap to warm.** This session's warm 1/1 round is 52.5k / 53.4k. Against the lowest warm round measured on these kernels (~46k, k53), r24 closes **75%** of the cold-to-warm round gap; against its own sessions' warm round it closes 77%. Replay throughput is 29.7 cycles/line in sim at 12 lanes (8 lanes: 37–38); a warm switch consumes its ~840 lines at ~24 cycles/line. One-cycle wide install reaches 24.5 cycles/line in sim but does not fit beside 12 lanes on the xc7z020 (r23: placement short by 94 slices); r25 (10 lanes + wide install, 27.7 cycles/line in sim; FPGA `928f40d5e`, 50,439 LUTs, WNS +0.006 ns) ran two sessions without a freeze at 118.5k / 115.7k (2.78–2.84x): no gain over r24, and its per-phase switch drain is unchanged (10.1–10.6k), so install speed does not bound the board drain. r24 is kept for its timing margin.

**Memory-latency sensitivity (sim, `replay_latency`, 208 lines; cycles per replayed line).** Replay throughput is lanes divided by round-trip, so it scales with DRAM latency. A warm switch consumes its lines at ~24 cycles/line.

| fake DRAM latency (cycles) | 8 lanes | 12 lanes | cold read of 208 lines | warm read |
|---|---|---|---|---|
| 80 | 26.9 | 22.8 | 23.3k | 1.46k |
| 160 (board-equivalent, used for all results) | 36.9 | 29.7 | 40.0k | 1.46k |
| 240 | 46.9 | 36.7 | 56.6k | 1.46k |

At 80 cycles, 12 lanes outrun a warm switch's consumption rate. At 160 and 240 they fall behind it, and the switch drain then waits on DRAM.

**Limitations of the current result.**
- *The waker's syscall starts cold.* The benchmark thrashes all caches right before FUTEX_WAKE, and the earliest kernel trigger is trap entry. The wake phase therefore costs ~26–27k per half-round vs 9.2k warm. Of its I misses, 21–30 are table lines at median positions 44–82 that are fetched but arrive late. The table (380 lines) fits the 512-line L1 I, so this is latency, not self-eviction. Starting replay earlier would need a trigger before the syscall (e.g. user space), which the kernel cannot know about in general.
- *Lane count is capped by the device.* 12 lanes use 94% of the xc7z020's LUTs; 12 lanes plus wide install do not place. On the board, the switch drain (9–10k vs 1.3k warm) stays bounded by the lane round-trip.
- *Orphan replay replies.* The drain makes 12 lanes stable, but the source of replies matching no issued slot is not yet identified.
- *Per-build code table.* The kernel code table is measured on the exact kernel build. A remapped table from a different layout lost 20k per round (k55 with the k53 table).
- *Warm reference varies* from 46k to 55k with kernel layout, because the 1/1 case still takes I misses. Gap closure is quoted against the lowest (46k).
- *Session spread.* The tosw phase is bimodal across sessions of the same image and kernel (7k vs 21–23k), which moves the round by ~1–3k.

# Earlier best (board, image r19b, kernel k55 `+kl`, 2026-12-02)

At 12/12 KiB ping-pong with every turn thrashing L1 I, L1 D and L2, the replayed round is 124.5k / 124.3k in two sessions (`board-r19-k55-f`, `board-r19-k55rep`), against ~331k cold: 2.66–2.67x e2e and 3.48x net, fg_lat 64.1–65.1k (2.48–2.55x). 8/8: 2.58x; 4/4: 2.34x; `+kd` 12/12: 132.9k (2.49x, fg_lat 60.5k). No freeze or oops in either session.

k55 = k53 plus one change: the shared kernel code table fires at trap entry (`entry.S`, right after `_save_context` saves t0; the replay mode is mirrored into `thread_info`, whose line the entry path already loads) instead of in `do_futex`. Before, the trap/syscall entry path (`_save_context` .. `do_futex`) ran ahead of the trigger and missed serially; wake-phase in-table I misses fall from 34–41 to 20.5 per window. The table must be re-measured on the new kernel: the k53 table remapped by symbol gave 144.6k because the changed entry code fell out of it.

**Gap to warm.** Against the k53 sessions' warm 1/1 round (45.9–47.7k), k55 closes 72–73% of the round gap (k53: 70–72%). k55's own warm 1/1 round is slower, 51.5k / 55.3k (its warm wait path takes ~22 I misses vs 8 under k53, a code-layout effect in the uninstrumented warm path); against that in-session reference the closure would read 74–75%, but we quote the lower figure. The remaining gap: the waker's FUTEX_WAKE starts fully cold (the thrash runs right before it), so its first lines miss before any trigger can fetch them; the switch drain is bounded by replay throughput (37–38 cycles/line at 8 lanes). The 12-lane image r20 brought the round to 119.6–123.2k with k53 but froze in both of its sessions; r24 (above) fixes the freeze.

**Previous best (k53, same image):** 125.8k / 128.2k / 130.6k in three sessions (`board-r19-k54-f`, `board-r19-k53-f`, `board-r19-k53rep`), 2.51–2.63x e2e, 3.21–3.44x net, fg_lat 64–68k.

# Previous headline: Linux context-switch replay on the board (image r18, kernel k50, 2026-12-01)

Two Linux processes ping-pong over a shared futex on the PYNQ-Z2 BlackParrot image r18 (512-entry kernel code table, 8 I-prefetch lanes; WNS +0.153 ns, 47,528 LUTs). Every turn thrashes L1 I, L1 D and L2 (`+th256`), so every post-switch hit comes from replay. Kernel k50 = k43 (code table fired at futex entry) + k47 (each task's kernel stack, task_struct, mm and the run queue replayed at FUTEX_WAKE) + k50 (`sched_clock` reads the cycle CSR instead of the trapping `time` CSR); code table measured from the same kernel, 375 lines including the OpenSBI lines (`k50-schedclk-fresh.nbf`); benchmark dyn32 (`sdrain+kd+sym+th256`). Session `board-r18-k50final` (repeat of `board-r18-k50`/`-f`):

| cell | cold → replay (round) | e2e | fg_lat cold → replay | net |
|---|---|---|---|---|
| 12/12 KiB ping-pong (both replay) | 351.6k → 139.5k | 2.52x (2.37x vs the 330.8k no-replay control) | 172.9k → 63.4k (2.73x) | 3.16x |
| 8/8 | 303.8k → 136.6k | 2.22x | 147.8k → 61.3k (2.41x) | 2.53x |
| 4/4 | 285.1k → 131.8k | 2.16x | 138.4k → 58.6k (2.36x) | 2.31x |
| 12/12 one-sided (only the foreground replays) | 335.3k → 230.0k | 1.46x | 163.8k → 118.1k (1.39x) | 1.56x |
| no-replay control, 12/12 thrash | 330.8k → 331.7k | 1.00x | 1.00x | 1.00x |
| warm target: 1/1 KiB, no thrash, no replay (off-run) | 56.8k | | 25.7k | |

**Gap to warm.** Against the warm switch at the same footprint (~57k round: the warm switch path, as warm 12 KiB requests cost about the same as 1 KiB ones), replay closes ~70% of the round gap (taking the lower 330.8k cold) and ~72% of the fg_lat gap; replayed requests run at ~2k cycles (warm ~1k). Across the k50 sessions the 12/12 replay round is 139.5–142.6k. **What remains** (per-round phase counters): the waker's own futex-wake syscall, which runs right after its cache-thrashing turn (34–38k vs 10–12k warm, ~70 D misses left), and the switch-time drain that refills the incoming 12 KiB footprint from DRAM (~12k vs 1.5k). See Limitations below for these and for the open I-replay hazard (one oops in a rejected variant, k48), the per-build code table, the weaker one-sided case, and the run-to-run spread (the no-replay 1/1 control's on-run reads 0.83–0.96x of its off-run in recent sessions, so off-runs are used as the warm target).

## Learned kernel-data lines (image r19b, kernels k52/k53, board, 2026-12-01)

Image r19b = r18 + the core cache-miss trace (FPGA `6be682ce5`, WNS +0.447 ns, 47,775 LUTs, 76 BRAM tiles). k52 arms the D-miss trace around each task's first 8 FUTEX_WAKE calls and adds lines that miss in at least half of them to that task's kernel-data record (`+kl`, benchmark dyn33). k53 writes these learned lines first in the slot and skips run-queue duplicates. In k52 they were appended last, and the 256-line slot limit cut off the second task's lines. Same session, fresh code table (`board-r19-k53-f`), 12/12 KiB, both sides replay, `+th256`:

| policy | round cold → replay | e2e | fg_lat | net | wake syscall (cycles / D misses) |
|---|---|---|---|---|---|
| `+kd` (k47 objects) | 330.6k → 137.3k | 2.41x | 160.0k → 62.8k (2.55x) | 3.00x | ~35k / ~70 |
| `+kl` (k53 learned, first) | 326.8k → 128.2k | **2.55x** | 159.0k → 66.1k (2.41x) | **3.27x** | ~30k / ~42 |
| `+kl` 8/8 | 303.7k → 127.5k | 2.38x | 148.1k → 62.9k (2.35x) | 2.76x | |
| warm 1/1 (off-run) | 45.9k | | 20.4k | | |

**Repeat (`board-r19-k53rep`, same NBF, independent session, no oops):** at 12/12 both sides, `+kl` 327.6k → 130.6k (2.51x, net 3.21x, fg_lat 67.6k) vs `+kd` 327.7k → 136.6k (2.40x, net 2.98x, fg_lat 63.9k). 4/4 `+kl`: 2.21x. One-sided `+kl` (only the foreground replays): 1.61x. No-replay thrash control: 1.03x. Warm 1/1 off-run: 47.7k. Across the two sessions, `+kl` 12/12 is 128.2–130.6k, closing 70–71% of the gap to warm; the ~6–9k round gain over `+kd` and the ~3–4k fg_lat cost both reproduce.

**Early partner data does not help (k54, rejected, `board-r19-k54-f`):** k53 plus k48's trigger of the woken partner's user-data slot at the waker's FUTEX_WAIT entry. Unlike k48b, it keeps the code-table fire, and no oops occurred. 12/12: `+kx` 126.7k vs `+kl` 125.8k (2.58x vs 2.63x, the best `+kl` session so far). The waker's wait/switch path grows 9.7k → 14.5k and the switch drain stays at 13.0k, so the early fill competes with lines the waker needs and saves nothing. This is consistent with the refill-bandwidth floor below.

k52 (learned lines last) gave 131.0k vs 136.3k in its own session (`board-r19-k52-f`). Learned lines save ~9k per round (~70% of the gap to warm closed at 12/12, taking this session's 45.9k warm 1/1). They cost ~3–4k of fg_lat in both k52 and k53, because the larger slot (232 vs 196 lines) still drains while the foreground switches in. **Wake-syscall limit:** ~42 D misses remain, even though the learned lines are now in the slot. The slot fires at FUTEX_WAKE entry, so these lines arrive while the syscall already demands them. An earlier trigger (k48) is the only way past this, and it reproduced the open I-replay hazard.

**Refill-bandwidth floor (why the remaining ~30% is hard).** Because every turn thrashes L1 I, L1 D and L2, each switch must move its whole footprint from memory again. That is the incoming side's code table (378 lines in k53), the shared kernel-data slot (232) and the user footprint plus stack (~233): about 840 lines per switch, ~1,690 per round. The image models DRAM with a 160-cycle response delay (`BP_AXI_RESPONSE_DELAY=160`). Replay uses 8 lanes, the most that fits on the xc7z020 (12- and 16-lane images failed placement), and moves a line every 38–45 cycles (`replay_latency` on the board, and the drain rate in the phase counters). So a round carries ~64–76k cycles of refill traffic. In ping-pong nothing else is runnable while the incoming task waits, so this traffic can overlap only with the waker's own wake/switch path. Added to the 45.9k warm round, refill without overlap gives ~110–122k; k53's 128.2k is within ~5–15% of that bound. This is a rough bound, not a measured floor. The marginal user line costs only 18–28 cycles per round-line: 4/4 vs 12/12 differ by 4.6–7.2k for 256 lines (`board-r19-k54-f`, `board-r19-k53rep`), so user data already partly overlaps. The fixed per-switch kernel code and data (~610 lines) are the part that mostly cannot. To get much closer to warm needs one of three things: more refill bandwidth (more lanes, i.e. a bigger device or smaller core, or lower memory latency), fewer lines (smaller tables lose coverage; the min-0.5 table with 295 lines was slower), or something else running during the refill. The third is the next phase: a resident hardware context runs while the incoming task's lines arrive.

# Linux replay with a 1 GHz timebase (board, image r16, kernels k41–k44, 2026-12-01)

**Supersedes the Linux numbers above for interpretation.** All earlier Linux board results (k31–k40) ran with timer ticks every 40k core cycles: `mtime` counts the 20 MHz core clock (CLINT `mtimesel` resets to the core clock) while the device tree declares 10 MHz. With caches thrashed a tick handler costs ~45k cycles, so ticks made up most of the measured "Linux switch path", and CFS slices were ~7.5k cycles. Kernel k41 declares a 1 GHz timebase, so tick (4M cycles) and slice spacing match a 1 GHz core; guest wall-clock time then runs ~50x slower than real time, which the cycle-based benchmark does not use.

Setup: image r16 (FPGA `6ad817b3d`, BP `e75e581c1`-line RTL with 2 I-prefetch lanes and the miss log, WNS +0.015 ns), benchmark dyn29, 48 rounds × 4 repeats per cell, ABBA on/off, every turn thrashes L1 I/D and L2 (`+th256`: 256 KiB data + 64 KiB code, timed and subtracted). `sym` = both processes replay their own footprint; `ks` = the task's kernel switch lines (stack top, task_struct, thread, mm, page tables) are added to its data slot. Metrics: e2e = whole round; net = whole minus the cold background request; fg_lat = from the background's yield to the end of the foreground request.

| config (12/12 KiB unless noted) | kernel / table | e2e cold → replay | net | fg_lat cold → replay | session |
|---|---|---|---|---|---|
| warm reference: 1/1 KiB, no thrash | k42 | 80.7k | — | 37.6k | `board-r16-k42-warm` |
| data only, sym+ks | k41 (wakeup arm) | 360.5k → 306.4k (1.18x) | 1.20x | 177.4k → 149.0k (1.19x) | `board-r16-k41` |
| data only, sym+ks | k42 (arm on switch-out) | 364.0k → 276.8k (1.32x) | 1.37x | 176.0k → 134.1k (1.31x) | `board-r16-k42` |
| data only, one-sided | k42 | 372.4k → 327.9k (1.14x) | 1.16x | 180.4k → 139.2k (1.30x) | `board-r16-k42` |
| code+data, sym+ks | k43 + 221-line static table | 367.1k → 260.0k (1.41x) | 1.49x | 179.5k → 124.7k (1.44x) | `board-r16-k43fw` |
| **code+data, sym+ks** | **k43 + 256-line measured table** | **362.6k → 219.5k (1.65x)** | **1.81x** | **177.0k → 104.7k (1.69x)** | `board-r16-k43meas` |
| **code+data, sym+ks, 8/8** | **k43 + measured table** | **333.3k → 218.3k (1.53x)** | **1.61x** | **161.2k → 104.9k (1.54x)** | `board-r16-k43meas` |
| code+data, one-sided+ks | k43 + measured table | 358.2k → 287.8k (1.24x) | 1.29x | 174.0k → 133.4k (1.30x) | `board-r16-k43meas` |
| code+data, sym+ks + own kernel lines at FUTEX_WAKE | k44 (remapped table) | 356.4k → 227.0k (1.57x) | 1.70x | 171.9k → 108.0k (1.59x) | `board-r16-k44` (not adopted) |

**Lean image r17 (FPGA `cef3b4d6c`, 8 I-prefetch lanes, WNS +0.244 ns, 47,287 LUTs), k43 + measured table, session `board-r17-k43meas`:**

| config | e2e cold → replay | net | fg_lat cold → replay | switch-in I / D misses (replay) |
|---|---|---|---|---|
| warm reference: 1/1 KiB, no thrash | 73.6k | — | 32.9k | 84 / 13 |
| no replay (base control), 12/12 | 357.9k → 356.9k (1.00x) | 1.00x | 1.01x | 403 / 394 |
| data only, sym+ks, 12/12 | 357.9k → 275.4k (1.30x) | 1.35x | 173.7k → 132.4k (1.31x) | 400 / 176 |
| code+data, one-sided+ks, 12/12 | 356.9k → 276.6k (1.29x) | 1.34x | 173.8k → 133.1k (1.31x) | 388 / 182 |
| **code+data, sym+ks, 12/12** | **357.7k → 207.2k (1.73x)** | **1.91x** | **175.2k → 99.0k (1.77x)** | 195 / 179 |
| **code+data, sym+ks, 8/8** | **327.7k → 198.3k (1.65x)** | **1.76x** | **161.2k → 94.8k (1.70x)** | 192 / 176 |

Breadth and repeat on r17 (session `board-r17-k43meas-b`): the 12/12 sym cell repeats at 356.4k → 203.1k (1.76x e2e, 1.95x net, 1.80x fg_lat); 4/4 sym gives 301.1k → 194.7k (1.55x, net 1.59x, fg_lat 1.58x); one-sided 12/64 without thrash gives 1.12x e2e, 1.33x net, 1.52x fg_lat (114.3k → 75.2k). A no-replay control whose on and off runs are identical (4/4, no thrash) differs by 3% (0.97x), which bounds run-to-run noise.

**Image r18 (FPGA `95847431d`, BP `c47d3b227`: r17 plus a 512-entry kernel code table, WNS +0.153 ns, 47,528 LUTs, 74 BRAM), k43 + 380-line measured table (`k43-fw380-ipx512.nbf`), session `board-r18-fw380`:**

| config | e2e cold → replay | net | fg_lat cold → replay | switch-in I / D misses (replay) |
|---|---|---|---|---|
| warm reference: 1/1 KiB, no thrash | 69.5k | — | 32.5k | 83 / 14 |
| no replay (base control), 12/12 | 358.8k → 357.2k (1.00x) | 1.01x | 0.99x | 404 / 396 |
| data only, sym+ks, 12/12 | 357.7k → 276.7k (1.29x) | 1.35x | 175.1k → 134.1k (1.31x) | 405 / 179 |
| code+data, one-sided+ks, 12/12 | 358.3k → 263.9k (1.36x) | 1.43x | 173.7k → 131.2k (1.32x) | 379 / 182 |
| **code+data, sym+ks, 12/12** | **357.7k → 181.3k (1.97x)** | **2.26x** | **175.3k → 85.6k (2.05x)** | **124 / 176** |
| **code+data, sym+ks, 8/8** | **327.6k → 175.7k (1.87x)** | **2.03x** | **159.7k → 82.6k (1.93x)** | 124 / 177 |

**Kernel data slot at FUTEX_WAKE (k47, image r18, remapped 380-line table, session `board-r18-k47`, benchmark dyn30 `+kd`):** each ping-pong task's footprint config also builds a shared data slot (`kernel-0047-kernel-data-slot.diff`): both tasks' kernel stack top (2 KiB) and base line, their whole task_struct, mm head, and the measured run-queue lines (~196 lines). A task in replay mode replays it at FUTEX_WAKE entry, so the waker's wake syscall finds the objects its own thrash evicted.

| config (same kernel, same session) | e2e cold → replay | net | fg_lat cold → replay | switch-in I / D misses (replay) |
|---|---|---|---|---|
| control: code+data, sym+ks, 12/12 | 358.2k → 188.0k (1.91x) | 2.16x | 174.4k → 90.3k (1.93x) | 131 / 188 |
| **+ kernel data slot (+kd), 12/12** | **357.9k → 175.0k (2.04x)** | **2.37x** | **175.0k → 82.0k (2.13x)** | 130 / 135 |
| + kernel data slot (+kd), 8/8 | 329.2k → 163.1k (2.02x) | 2.23x | 159.6k → 76.4k (2.09x) | 124 / 129 |

A second session with a code table re-measured from this kernel's replay-off windows (`board-r18-k47f`; only 295 lines passed the 50% threshold over 12 windows, so I misses rose to 160) repeats the gain: +kd 1.89x vs +ks 1.82x at 12/12, switch-in D misses 133 vs 179. The kernel data slot removes ~50 D misses per switch-in and adds 4–7% end to end; with it the 12/12 cell closes ~63% of the cold-to-warm round gap (warm 69.5k) and ~65% of the fg_lat gap.

Repeat (`board-r18-k47r2`, same image and NBF, benchmark dyn31): +kd 12/12 sym gives 359.5k → 174.8k (2.06x e2e, 2.40x net, 176.9k → 81.9k = 2.16x fg_lat); 4/4 sym 1.90x (fg_lat 1.99x); no oops or errant store.

**Current best: k50, no M-mode trap in the switch path (`board-r18-k50`, `-f`).** k50 (`kernel-0050-sched-clock-cycle-csr.diff`, on top of k47) makes `sched_clock()` read the core cycle CSR 0xcc0 (same clock as `mtime`, readable in S-mode) instead of the `time` CSR that BlackParrot lacks, so `__schedule` no longer traps to OpenSBI. This platform fix speeds up every configuration, warm included; the code table (measured fresh, 375 lines incl. firmware) is `k50-schedclk-fresh.nbf`.

| 12/12 sym +kd (two sessions) | cold | replay | e2e | fg_lat cold → replay | net |
|---|---|---|---|---|---|
| `board-r18-k50` (remapped table) | 330.7k | 142.6k | 2.32x | 161.3k → 66.3k (2.43x) | 2.85x |
| `board-r18-k50-f` (fresh table) | 339.5k | 140.6k | 2.41x | 165.4k → 65.2k (2.54x) | 3.00x |
| warm target: 1/1 KiB, no thrash (replay-off runs) | 55.5–56.0k | | | fg_lat 25.1–25.4k | |

Against the warm switch this closes 68–70% of the round gap and ~72% of the fg_lat gap (4/4: 2.09–2.10x). Per round (phase counters, replay vs warm): waker's wake syscall 34–38k vs 10–12k (I 37–42 vs 15–21, D 67–82 vs 1–7 misses), switch with drain 12.1–12.4k vs 1.5k, rest of the waker's turn 4–5k vs 4.5–9k, return 4–5k vs 2–3k, request 2.0k vs 0.4k. The no-replay 1/1 control's on-run read 0.90–0.93x of its off-run in these sessions (0.89x in `board-r18-k47fw`): the replay-off runs are used as the warm target.

**Firmware code in the code table (`board-r18-k47fw`, k47, 408-line table incl. 38 OpenSBI lines, `k47-fwtab.nbf`).** BlackParrot has no `time` CSR, so `sched_clock()` in `__schedule` traps to OpenSBI for emulation on every switch; with caches thrashed that firmware path ran cold (~38 I misses per switch side) and was never replayed. With its lines in the table, +kd 12/12 sym replay rounds take 157.1k (fg_lat 73.9k; switch-in I misses 83, warm 80) vs ~175k before; against the usual ~359k cold round that is ~2.29x e2e and ~70% of the gap to the warm target closed (this session's cold run was 376.5k: 2.40x / 2.50x fg_lat / 2.92x net). 4/4 sym: 301.6k → 140.5k (2.15x). The no-replay 1/1 control read 0.89x this session (69.1k vs 77.4k), the largest run-to-run spread seen so far.

**Warm target.** The ideal is a fully warm switch at the same footprint: the warm switch path (1/1 KiB round, 68.5k, of which ~1.4k is the two tiny requests) plus two warm 12 KiB requests (~1k each, solo), about 69k per round and ~32k fg_lat. Against it, k47 closes ~64% of the round gap (2.06x of a possible ~5.2x) and ~65% of the fg_lat gap. Replayed requests are already near warm (2.2k vs ~1k); the remaining ~106k per round is the switch path (see Limitations). A 12/12 no-thrash, no-replay cell (155.2k round) is not a meaningful target: how much of it stays warm depends on L1 capacity (two 12 KiB footprints plus the kernel do not fit, so each request still takes ~29k cycles); it only shows that L1 conflicts alone already cost ~29k per request without replay.

With the in-session warm reference r18 closes ~61% of the cold-to-warm round gap and ~63% of the fg_lat gap at 12/12 (59% at 8/8), up from ~53% on r17. The larger table covers all ~380 kernel code lines that miss on the switch path, so replayed switch-in I misses fall from ~195 to ~124, close to the warm path's 83. The remaining gap is now mostly the ~176 D misses per switch-in. The 512-entry table costs +241 LUTs over r17 and no BRAM. No errant stores, freezes or oopses occurred in the session.

Breadth and repeat on r18 (session `board-r18-fw380-b`): the 12/12 sym cell repeats at 358.3k → 185.0k (1.94x e2e, 2.21x net, 176.6k → 88.0k = 2.01x fg_lat); 4/4 sym gives 302.3k → 167.5k (1.80x, net 1.88x, fg_lat 1.84x); one-sided 12/64 without thrash gives 1.12x e2e, 1.32x net, 1.57x fg_lat (117.2k → 74.7k). The no-replay 4/4 control (on and off identical) reads 0.95x this session, so run-to-run noise is up to ~5%.

With r17's warm reference this closes ~53% of the cold-to-warm round gap and ~54% of the fg_lat gap at 12/12 (51% at 8/8). Moving from 2 to 8 I-prefetch lanes cut the replayed switch-in I misses from ~235 to ~195.

Against the warm reference (~81k per 12/12 round with a 1 KiB working set, ~38.6k fg_lat), the best configuration closes about 51% of the cold-to-warm round gap and 52% of the fg_lat gap (data-only k42: 31%).

What changed, in order: (1) the 1 GHz timebase removed tick noise; (2) k42 arms replay when a task leaves the CPU to another user address space, not only at wakeup — a foreground preempted by the partner it just woke never sleeps, so ~1/3 of its returns were not replayed; with k42 every return replays (hooks 48/48) and the foreground request is warm (2.1k cycles and 3–4 D misses; solo 986 cycles); (3) the firmware kernel code table was stale (16 lines recorded on an older kernel) since k34, so code replay had been effectively off; regenerated tables fix this, and k43 also fires the table at futex entry so the outgoing task's wake syscall runs on prefetched code.

## Limitations (1 GHz-timebase results)

- **Remaining gap is the cold kernel path.** On r18 per switch-in about 124 I misses (warm: 83) and ~176 D misses (warm: 14) remain, so data is now the main gap (on 256-entry images the table holds only 256 of the ~380 code lines that miss, leaving ~195 I misses); ~118 of the D misses are kernel heap lines in the wake syscall (task structs, stack, run queue, futex hash, page tables). Replaying the task's own kernel lines at FUTEX_WAKE (k44) removed only ~16 of them and cost ~30 more I misses, so it is not adopted.
- **Where the remaining gap is (k47, per-round kernel phase counters, `board-r18-k47r2`, 12/12 sym, mean of 16–19 matched rounds per run).** Waker's futex-wake syscall up to the partner's wakeup: cold 91k cycles (285 I / 136 D misses), replay 49.5k (78 / 104), warm 1/1 14k. Rest of the waker's turn: 4.7–9.6k (warm 6–15k). Switch including the replay drain: 12.6–14.5k (warm 1.7k; the drain refills the incoming task's 233 lines at ~45 cycles per marginal line, 4/4 drains 105 lines in 6.4–8.8k). Return to user: 4–7.5k (warm 3k). Request: 2.0k (warm 0.6k). So ~35k of the ~50k excess fg_lat is the waker's own syscall, which runs right after its cache-thrashing turn: its code and kernel-data replays fire at syscall entry and race the syscall's demand misses, and nothing earlier knows the syscall is coming. ~11k is DRAM time to refill the incoming footprint. Triggering the partner's data earlier (at its wakeup, k46, or at the waker's FUTEX_WAIT, k48) did not help: fills are starved while the syscall misses, and skipping the code table at FUTEX_WAIT cost more than the overlap gained. (Single-round miss-log windows show shorter wake phases, 9–22k, than these per-round means; the counters are the authoritative figures.)
- **The code table is per kernel build.** It is measured from miss-log windows of the same kernel binary (`tools/gen_measured_prefix.py`) and moved to a rebuilt kernel by symbol+offset (`tools/remap_prefix.py`), which loses some accuracy.
- **One-sided replay gains less (1.24x e2e on r16, 1.36x on r18)**, because the code table fires at futex entry only for tasks in replay mode; the unconfigured partner's wake syscall stays cold.
- **Images.** r16 is a diagnostic image with 2 I lanes; r17 has 8 lanes; r18 adds the 512-entry code table and is the measurement image (best numbers, table above).
- **I-replay hazard (open).** Earlier kernels saw freezes and errant guest stores only in I-code-replay modes. The adopted configurations (k43/k47 on r16–r18) ran clean in every session, but k48, which also started the woken partner's data replay at the waker's FUTEX_WAIT entry together with the code table, took an illegal-instruction oops on a line-straddling RVC instruction whose low half (end of a code-replayed line) was fetched wrong (`board-r18-k48`). A bare-metal stress case with RVC line-straddling code and concurrent code+data replay passes in simulation (`replay_race_stress` case 9, 512-entry model), so the trigger likely needs virtual memory (I-TLB/page walks) or board DRAM timing; the root cause is not found and the hazard is not claimed fixed.
- **Thrash scale.** The thrash (256 KiB + 64 KiB code per turn) is sized for the FPGA's 128 KiB equal-area L2; a realistic ASIC-cost baseline would allow a smaller thrash.

# Address replay under Linux on the PYNQ-Z2 (board, 2026-11-29)

Two Linux processes ping-pong over futexes on the replay image: a 12 KiB foreground scan, and a 256 KiB background scan that thrashes L1 I, L1 D and the 16 KiB L2. `fg_lat` runs from the background's yield to the end of the foreground request; `fg_work` is the request body alone. Benchmark `linux-tests/scheduler_replay_footprint_benchmark.c`; kernel k33 (replay modes 10/16/17/18, kernel switch lines); per-round medians, board only.

## Status before the dirty-filter fix (image r8, BP `c11ef11f1`, WNS +0.068 ns)

| policy (bg 256 KiB) | fg_work off → on | fg_lat off → on | whole off → on |
|---|---|---|---|
| wake (trigger at wake) | 175.8k → 16.7k | 399.1k → 398.3k | 2099k → 2143k |
| sdrain (trigger at switch, drain late in switch) | 152.4k → 16.9k | 399.7k → 462.0k | 2132k → 2429k |
| sdrain + kernel switch lines | 140.7k → 13.2k | 399.0k → 477.5k | 2118k → 2709k |
| warm reference (base, bg 1 KiB) | 122–131k | 278–304k | 480–539k |

Replay makes the request body warm (misses fall about 10 times), but the handoff does not improve: a 197-line replay costs 67–69k cycles, as much as a cold request. In bare-metal simulation the same replay takes about 4.6k cycles.

## Root causes found

1. **Replay reads went through the blocking L2.** A replay read may bypass the L2 only if the L2 dirty filter reports the line clean. On r8, 59–62 of 128 filter rows were sticky (always dirty), so 93% of replay reads (183 of 197) were refused. An instrumented kernel showed 0 sticky rows at `paging_init`, about 35 before the initramfs unpack and about 58 before init, then flat. In user space, only `fence.i` (a full L1 D flush on BlackParrot) added rows.
2. **The filter leaked entries.** The slice acknowledges a multi-beat write before its last beat is accepted, and the filter counted writes at the last beat. The ack was applied first and left the entry at pending=1 forever (traced in simulation). Separately, a transiently full row (a flush burst) turned sticky permanently.
3. **Fix (BP `3c022552c`):** count writes at the first beat, and hold a write at the slice input until its row can take it (row admission), plus clear entries the L2 wrote back while pending (`eb5dd81cf`). Simulation: fence.i flush stress with a 3-way table goes from 117 sticky events to 0, with replayed data checked and unsafe=0; production table regressions unchanged (h-t0-m4 1.214x, pp-m4 97.4%/96.0%).

## After the fix (image r9, BP `3c022552c`, FPGA `e8e1210d6`, WNS +0.016 ns)

The filter stays at 0 sticky rows and 0 denied reads through boot and every session (BPFILT probes at `setup_arch`, `paging_init`, initramfs start and before init; `filt=0` in every probe). The 197-line probe replay takes 10.2k cycles (median, r8: 66–69k), and touching the replayed lines afterwards costs 2.7k cycles instead of 66.7k cold. Logs: `board-linux-r9`, `-r9b`, `-r9c`.

One-way handoff, background 256 KiB scan, `fg_lat` per round (n=2 repeats; run-to-run noise about 10%). "Cold" is the mean of the replay-off runs on the same image; "warm" is `base` with a 1 KiB background.

| fg working set | warm | cold | sdrain + kernel switch lines | sdrain | wake | share of cold-to-warm gap closed (best) |
|---|---|---|---|---|---|---|
| 4 KiB | 186k | 316k | **251k** (1.26x) | — | 296k | 50% |
| 8 KiB | 203k | 353k | **264k** (1.34x) | 320k | 303k | 59% |
| 12 KiB | 335k | 385k | **345k** (1.12x) | 373k | 380k | 79% |

- The request body itself becomes warm or better: `fg_work` with replay is 7–21k cycles against 35–56k warm and 70–110k cold (8 KiB: misses i/d/l2 per round 43/25/75 replayed, 105/74/200 warm, 193/181/402 cold).
- **What remains is the kernel's own switch path.** Subtracting `fg_work`, the switch path costs about 150k warm, 248k cold and 243k with replay (8 KiB). Its L1 I misses (about 600 per round with replay against 420 warm) and extra D misses are not in the replayed footprint: the kernel-switch-line option covers only the incoming task's stack, task_struct, mm and page tables, not the waker's wakeup and schedule code that runs before the trigger.
- **wdrain (wake trigger, late drain) is worse than cold** (12 KiB: 416k against 379k off); do not use it.
- **Ping-pong with a streaming partner (r9b) is worse than cold** for the sdrain modes (12 KiB: sdrain+ks 403k, sdrain 515k, against 368–370k cold, warm 270–313k). There the background registers 256 lines of its 4096-line stream, which it never reuses, so its replay is pure cost. Symmetric ping-pong with cache-sized working sets on both sides is measured separately (r9d).
- **r9 can freeze.** One of four r9 boots hung during the initramfs unpack, and the symmetric ping-pong session (r9d) froze in its second case; in both, the two final `minstret` reads are identical, so the core stopped retiring (a passing session shows them about 100 apart). Diagnosis: row admission holds a write until its filter row has a free way, so a row holding an entry that never clears blocks the slice input forever, including the traffic that would free the row. BP `e9fc173df` bounds the hold (after 4095 cycles the write is admitted and the row turns sticky, the old safe behavior; writes to sticky rows are never held). Simulation with forced escapes: 64 escapes, DATACHECK 0, unsafe 0; production regressions unchanged. Image r10 routes it.
- Before freezing, r9d measured symmetric 12/12 KiB ping-pong `fg_lat` 316–324k off (n=3) and, for sdrain + kernel switch lines, 380k off against 330k on (n=1), with the partner's own work falling from 152k to 58k cycles.
- **The 248-line kernel code table (k33-fw248) hurts** (r9e, n=3): sdrain + kernel switch lines gives 313k at 8 KiB (264k with the standard kernel) and 418k at 12 KiB, worse than cold (377–392k); switch-path I misses rise to about 1000 per round.
- The `solo` warm-reference policy is broken (reports about 981 cycles and no misses); `base` with a 1 KiB background is used instead.

## Image r10 (BP `e9fc173df`, FPGA `0475cc64a`, WNS +0.010 ns)

Filter: 0 sticky rows at boot and in every case; denied replay reads per round 0–8 (`board-linux-r10c`, dyn20 counters). n=3 unless noted; warm = base with a 1 KiB partner.

| case | warm | cold (replay off) | best replay | speedup | gap closed |
|---|---|---|---|---|---|
| ping-pong 8/8 KiB | 171–183k | 300–308k | sdrain + kernel switch lines **243k** | 1.25x | about 48% |
| ping-pong 12/12 KiB | 294–305k | 316–344k | sdrain 328k / switch 318k (r10d, n=4) | about 1.0–1.06x | small |
| one-way 8 KiB, 256 KiB partner | 233–268k (r9c: 188–217k) | 332–348k | sdrain + kernel switch lines 299k | 1.14x | about 40–55% |

- In 12/12 ping-pong the work of both sides becomes warm (fg 150k → 22–41k, partner 150k → 13–28k cycles), but the handoff (`fg_lat` − `fg_work`) grows by about 100k, so the latency barely moves; sdrain + kernel switch lines there ranges from 345k (r10d) to 410k (r10). The cause is not denied replay reads (almost none). Unresolved.
- Warm references vary by up to 30% between sessions (same image and kernel), so gap fractions are approximate.

## Board freezes

Seven of 39 Linux sessions on replay images ended with the core no longer retiring (identical final `minstret` reads): r3 (three, two in `switch`), a5755 (during a file upload), r7 (`wdrain`), r9 (one boot, plus `sdrain+ks+sym`), r10 (`switch+sym`). Two happened with no replay active (boot, upload). The r10 bounded admission hold did not remove them (no row ever went sticky, so the hold never timed out). Not reproduced by `testing/rtl/replay_race_stress.c` (replay racing fence.i, stores, AMOs, overlapping triggers and eviction; 4 seeds, PASS).

Tooling: the board controller now detects a freeze (no retirement over three 20 s samples), reports, and ends the run instead of idling to the 70-minute limit (`/home/coyang/fpga-artifacts/freeze-detect-20261130`, default in `board_session.py`). The cfg-bus `npc` it read on r10d is only the boot vector, so image r11 (FPGA `1715e6c61`, `BP_FREEZE_OBSERVE`) adds the last committed PC and live HP0 AXI state on GP0.

## Limitations (Linux)

- **Warm Linux switches are half-cold on this core.** One real switch round trip to an idle partner evicts 70–105 of a 12 KiB working set's 192 lines from the 32 KiB L1 D (stock kernel29 and the replay kernel alike; window instruction counts confirm no other code ran). The warm reference is therefore far above the solo request cost (3.2k cycles), and a late replay can in principle beat it.
- **The footprint is an oracle.** The benchmark supplies the line list (user pages plus optional kernel switch lines); nothing learns it.
- **The kernel I-side code table is static** (filled at boot from `icache_prefix.h`) and replays through the same filter path.
- **Configuration:** single core; FPU datapath stubbed; the BP clock runs at roughly 0.4–1M cycles per wall second on Linux; console transfers stall intermittently (retried automatically by `tools/board_session_retry.sh`).
- **12/12 ping-pong is not a thrashing case.** The board L1 D is 32 KiB (BlackParrot default geometry) and the L2 is 16 KiB, so two 12 KiB working sets (24 KiB) largely co-reside in L1; cold is only ~10% above warm (~330k vs ~300k) and replay has little to win there. The replay list holds at most 256 lines (16 KiB) per slot, below the L1 D size, so a symmetric ping-pong in which each side both thrashes L1+L2 and is fully replayed cannot be built on this configuration; the ping-pong headline is 8/8 KiB (cold ~304k vs warm ~177k, so the switch and partner evict much of each set), and one-way results use a polluting partner.
- **Equal-area comparison:** with a 128 KiB L2 and no replay hardware (kernel29), the same pair measures fg_lat about 252k (bg 64 KiB) and 277–307k (bg 256 KiB).

# Address replay on the PYNQ-Z2 board: validated (2026-11-28)

The lean replay image routes and the board reproduces simulation: replay closes 92–99% of the cold-to-warm switch-in gap and speeds up whole rounds by 1.19–1.22x.

**Image:** top `fpga/replay-lean-20261128` `908f975f8`, BP `c2e8bb91c`, job `20261128T123934Z-908f975f8`, Vivado 2024.2.
- **Utilization and timing:** 50,171 LUTs (94.3%), 83/140 BRAM, 10 DSP. WNS +0.004 ns, WHS +0.023 ns, no timing-loop exceptions.
- **Configuration:** 8 D-replay lanes, 8 I-replay lanes, 8 outstanding bypass reads, one 16 KiB L2 bank, HP0 response delay 160.
- **Replay flags:** fast scan, protect, chain, I-cache no-drain, single AXI ID.
- **Fit changes:**
  - dirty-filter table in distributed RAM
  - `BP_NO_FPU` (FP result paths zeroed)
  - `BP_ZP_LEAN` (no catch-up pipe, 1-bit dividers)
  - no observe counters
- **Define check:** the effective defines were confirmed from `BP-EXPERIMENT-CONFIG`.

**Sessions:** `board-ln3-*`. The simulation counterpart `ln8` uses the same defines. Gap = share of the cold-to-warm switch-in gap closed. References are measured on the same image.

| case | board gap | sim gap (`ln8`) | board whole-round speedup | board % of ideal |
|---|---|---|---|---|
| single-direction wake, t0 / t3 | 91.6% / 92.1% | 91.6% / 91.7% | 1.188x / 1.199x | 85.0% / 89.2% |
| single-direction early, t0 / t3 | 98.5% / 98.8% | 98.7% / 98.8% | 1.221x / 1.223x | 97.5% / 98.2% |
| ping-pong wake, A / B | 92.7% / 91.9% | 93.4% / 91.8% | 1.219x | 100.4% |
| ping-pong early, A / B | 96.9% / 96.5% | 98.2% / 98.5% | 1.203x | 94.4% |

**References on the board:**
- **Single-direction:** cold foreground switch-in 100.4k cycles, warm 8.0k; whole round 497.4k cold, 404.2k warm.
- **Ping-pong:** switch-in 62.2k/62.6k cold, 6.5k/6.1k warm.

Board references run about 4% above simulation (simulation: 476.4k cold, 387.5k warm). The extra time is in the background phase, from real DDR behind the delay shim.

**Replay latency (`replay_latency`, 208 lines):** 7,906 cycles on the board (38 per line) against 5,256 in simulation (25 per line). Replayed reads run at warm speed in both: 1,469 vs 1,464 cycles for 208 loads.

**Dirty-filter safety (simulation):** the queued filter was cross-checked against the original per-cycle model. `ln8` covered 2.1M reference-dirty query cycles with 0 unsafe answers; the only extra-dirty cycles (192) came from the post-reset sweep.

**Limitations:**
- **Wake mode is not at warm.** The foreground starts before replay finishes, which leaves 8% of the gap. With 16 lanes, simulation (`ln16`) reaches 94.6–96.3%, but whole rounds gain under 1%. A 16-lane image (job `20261128T151731Z-10d36fb65`) failed placement: it needs 11,453 slices and 10,573 are available. A 12-lane image (job `20261128T163434Z-85c7660e7`) also failed slice packing. In simulation (`ln12`), 12 lanes nearly matches 16: wake 93.1–95.1%, whole round 1.207–1.224x. Eight lanes is therefore the device limit with this core. More lanes would need a smaller core or a larger FPGA, and would gain about 3 points of wake-mode gap, under 2% of whole round. Early triggering, where replay starts before the switch, reaches 97–99%.
- **Not a Linux-capable core.** The FP datapath is stubbed. The benchmarks execute no FP arithmetic: `_start` only zeroes FP registers. Linux cannot run on this image. Dropping the catch-up pipe and the 2-bit dividers is timing-neutral in simulation: `ln8` matches `qf160` within 0.3% in every cell.
- **Equal-area baseline (board).** Image `fpga/equal-area-l2-20261128` `735a89bf4`, job `20261128T180600Z-735a89bf4`, sessions `board-ea6-*`. It has the same lean core and no replay flags, and spends the area on a 128 KiB L2 (512 sets): 43,063 LUTs, 97.5 BRAM, WNS +0.001 ns. The replay image uses 50,171 LUTs and 83 BRAM. In board cycles:

  | | 16 KiB L2, no replay | 128 KiB L2, no replay | replay (8 lanes) |
  |---|---|---|---|
  | single-direction fg switch-in | 100.4k | 95.8k | 15.8k wake / 9.4k early |
  | single-direction whole round | 497.4k | 488.9k | 418.8k wake / 407.2k early |
  | ping-pong switch-in (A / B) | 62.2k / 62.6k | 62.1k / 62.4k | 10.6k / 10.7k wake |
  | ping-pong whole round | 627.3k | 626.0k | 514.7k wake / 521.4k early |

  Against the equal-area baseline, replay is 1.17x (wake) and 1.20x (early) on single-direction whole rounds, and 1.20–1.22x on ping-pong. Foreground switch-in is 6.1–10.2x faster. Simulation `ea512` agrees: fg 91.7k, whole 468.3k. The larger L2 cannot hold the foreground because the background turn (112 KiB of code and data) sweeps it.
- **Bare-metal microbenchmarks only.** These are the hybrid single-direction and ping-pong microbenchmarks, not applications.

# Address replay on the PYNQ-Z2 board: first image (2026-11-27) — replay slows the board

> **Superseded (2026-11-28): these board images did not contain the replay design.** The Vivado flow (`cosim/tcl/vivado-utils.tcl`, `vivado_experiment_defines`) forwarded only whitelisted numeric defines and silently dropped every boolean flag: `BP_PREFETCH_AXI_BYPASS`, `BP_PREFETCH_OUTSTANDING`, `BP_ICACHE_PREFETCH_BYPASS`, `BP_REPLAY_HOLD_ON_DEMAND`, `BP_REPLAY_FAST_SCAN/PROTECT/CHAIN/ICACHE_NODRAIN`, `BP_PREFETCH_SINGLE_ID`, `BP_PREFETCH_OBSERVE`. The images `a5755b051`, `6fe2e7cc4` and `67e65c2b6` all synthesized the same design (identical 51,171 LUTs, WNS +0.375 ns), with replay through the non-bypass path and one outstanding read. The `BP-EXPERIMENT-CONFIG` line in each Vivado log shows this. The numbers below measure that unintended design; the "serialized" and "not the AXI ID" conclusions do not apply to the replay design. The corrected flow forwards the flags and errors on any unlisted `BP_*` flag (`fpga/replay-defines-20261128` `b55f0fe51`, 8 lanes, 8 outstanding).

Image: top `fpga/replay-fit-20261127` `a5755b051`, BP `855a2f1d7`, subsystems `f6ce99e`, job `20261128T001027Z-a5755b051`; 16 replay lanes, one L2 bank, delay 160. Routed at 51,171 LUTs (96.2%), WNS +0.375 ns, WHS +0.052 ns, no timing-loop exception. All 8 cells pass functionally (`board-fit1-*`), but replay makes the board slower:

| case | board fg / sw-in | simulation, same RTL (`lc160`) | board cold | board warm |
|---|---|---|---|---|
| single-direction wake (t0 / t3) | 143.5k / 140.4k | 12.3k / 12.6k | 100.4k | 8.0k |
| single-direction early (t0 / t3) | 74.1k / 76.5k (bg +86k) | 9.1k / 9.0k | 100.4k | 8.0k |
| ping-pong wake (A / B) | 83.5k / 94.7k | 8.5k / 9.0k | 62.2k / 62.6k | 6.5k / 6.1k |
| ping-pong early (A / B) | 52.5k / 53.6k | 7.7k / 7.8k | 62.2k / 62.6k | 6.5k / 6.1k |

Whole-round speedups on the board are 0.86–0.93x. The references agree with simulation (cold fg 100.4k vs 96.1k, warm 8.0k vs 8.0k), so the gap is specific to replay traffic. Different RTL and different recorded state are ruled out: the simulation model is built from the same `top_zynq` with delay 160 and 16 outstanding, and the status CSRs match bit for bit. (An earlier claim that a one-outstanding simulation, `lo160`, ruled out serialization was wrong; see below.)

**Replay reads are serialized on the board.** The `replay_latency` microbenchmark records N lines, evicts, triggers one D replay and times it to idle:

| N lines | board replay | board cold read | simulation replay (`lat160`) | simulation cold read |
|---|---|---|---|---|
| 1 | 261 | 397 | 226 | 379 |
| 16 | 3,146 | 3,227 | 426 | 3,081 |
| 208 | 40,306 (~194/line) | 41,822 | 5,256 (~25/line) | 39,945 |

After a replay, reading the lines costs the same as a warm read on both (board 909 vs 904 cycles at N=128), so replay installs the right lines; it is only slow. At a 20 MHz PL clock real DDR is a few cycles, so ~194 cycles/line is one 160-cycle response-delay round trip per line: each replay read waits for the previous one.

**Not the AXI ID.** The board path is a 1:1 AXI Interconnect (AXI4→AXI3) into HP0, not a SmartConnect. A single-ID image (`fpga/replay-singleid-20261127` `6fe2e7cc4`, subsystems `e6392150f`, `BP_PREFETCH_SINGLE_ID`: all replay reads use ID 1 and are matched in order) routes at the same 96.2% LUTs, WNS +0.375 ns, and changes nothing: N=208 replays in 39,746 cycles, and the matrix (`board-si1`) is 0.86–0.93x again (wake fg 142.2k / 139.0k). In simulation single-ID is cycle-identical to multi-ID (`si160` = `lc160`). Cause still unresolved. Next: an image with read-only HP0 counters (`fpga/replay-observe-20261128` `67e65c2b6`, `BP_PREFETCH_OBSERVE`, GP0 0x48–0x78, read on the board with `tools/read_pf_observe.sh`) to tell interconnect AR backpressure, slow HP0 returns and BlackParrot not issuing apart.

# Address replay: FPGA-fit configuration and 128 KiB L2 baseline (simulation, 2026-11-27)

The 24-lane, two-L2-bank replay image (route `20261127T223240Z-67aaa8f9d`, BP `855a2f1d7`) failed placement with DRC UTLZ-1: it needs 53,839 logic LUTs and PYNQ-Z2 has 53,200. A hierarchical report showed the replay controllers are small (204 + 77 LUTs); each L2 bank costs ~1.8k LUTs and the UCE per-lane state scales with lanes. The fit configuration uses 16 replay lanes and one L2 bank (top `fpga/replay-fit-20261127` `a5755b051`). Native delay-160 simulation, gap = share of the cold-to-warm switch-in gap closed:

| case | 24 lanes, 2 banks (`lh160`) | 16 lanes, 1 bank (`lc160`) |
|---|---|---|
| single-direction wake (t0 / t3) | 94.9% / 95.1% | 95.1% / 94.7% |
| single-direction early (t0 / t3) | 98.8% / 98.7% | 98.8% / 98.8% |
| ping-pong wake (A / B) | 96.7% / 94.4% | 96.3% / 94.6% |
| ping-pong early (A / B) | 99.4% / 96.9% | 97.8% / 96.8% |

One bank alone (`lb160`) is cycle-identical in most cells (replay fills bypass the L2); 16 lanes alone (`ln160`) matches `lc160`. Both cuts are free within noise.

Spending the area on L2 instead does not help this workload. A no-replay model with a 128 KiB L2 (512 sets, `ea160`), the largest L2 that fit the earlier equal-area image (`d2ed33b7a`), measures:

| benchmark | 16 KiB L2, no replay | 128 KiB L2, no replay | replay, fit config (`lc160`) | warm |
|---|---|---|---|---|
| single-direction fg switch-in + work | 96.1k | 91.7k | 9.0–12.6k | 8.0k |
| ping-pong switch-in (A / B) | 59.7k / 60.0k | 59.6k / 59.9k | 7.7–8.5k / 7.8–9.0k | 6.5k / 6.1k |
| ping-pong whole round | 601.1k | 599.8k | 491.1–499.1k | — |

A likely cause (not yet verified with L2 miss counters): the background turn (~112 KiB) plus the foreground working set nearly fills 128 KiB, so the cyclic sweep still evicts the foreground before it returns. Against the 128 KiB baseline, replay is 7.3–10.2x faster on single-direction switch-in and 1.20–1.22x on the ping-pong round. All numbers here are simulation; board numbers follow in a separate section once the fit image routes.

# Address record/replay: larger-L2 baseline (simulation, 2026-11-26)

The address-replay design (see WORK_LOG, 2026-11-25 onward) stores line addresses instead of line data. Its storage is about 8.5 KiB: a 256-entry code table (~1.1 KiB), four 256-entry data slots (~4.4 KiB) and 2x24 fill buffers (3 KiB). The matched baseline spends that area on L2 instead. Set counts must be powers of two, so it doubles the 16 KiB simulated L2 to 32 KiB, which is more than the replay storage. Native full-core simulation, `e_bp_unicore_zynqparrot_prefetch16k_cfg`, delay 160, cycles per round (3 measured rounds after 1 warmup), runs `l2x2-*` (`run_l2x2_base.sh`):

| benchmark | 16 KiB L2, no replay | 32 KiB L2, no replay | warm reference (32 KiB) |
|---|---|---|---|
| single-direction foreground switch-in + work | 95.9k | 95.8k | 7.9k |
| single-direction background turn | 380.1k | 380.1k | — |
| ping-pong switch-in (per side) | 59.9k | 59.9k | 6.2k |
| ping-pong whole round | 600.7k | 600.6k | — |

Doubling the L2 changes nothing: each background turn (64 KiB scan plus 48 KiB of code) flushes a 32 KiB L2 as completely as a 16 KiB one. Replay on the 16 KiB L2 (fix13 RTL, BP `32d44f8df`+`1862708bc`, 24 in flight, hold, code on the direct path; runs `h13-*`/`pp13-*`):

| benchmark | trigger | switch-in | whole round | speedup vs cold |
|---|---|---|---|---|
| single-direction | wake, code then data | 30.2k | 409.4k | 1.163x |
| single-direction | wake, both lanes at once | 32.5k | 413.2k | 1.152x |
| single-direction | early, code then data | 26.4k | 411.9k | 1.156x |
| single-direction | early, both lanes at once | 16.7k | 401.2k | 1.186x |
| single-direction | wake, data only / code only | 56.1k / 85.9k | 436.2k / 463.3k | 1.091x / 1.027x |
| ping-pong | wake | 11.3k / 12.2k | 502.5k | 1.195x |
| ping-pong | early | 8.6k / 8.8k | 511.4k | 1.175x |

Earlier replay numbers (22.7k single-direction wake) came from RTL with a frontend bug that assembled instructions from unrelated fetches (WORK_LOG, 2026-11-26) and are superseded.

The fix13 numbers are unchanged on BP `d70ec851e` (fix14, runs `f14-*`). That fix stops replay replies from taking the L1 data port from an ordinary eviction (WORK_LOG, 2026-11-27). The race did not fire in these runs, so every cycle count is identical.

Demand cap (`BP_REPLAY_DEMAND_CAP`, BP `18e3e8d00`): while either cache has an ordinary miss outstanding, at most N replay reads stay in flight. Single-direction foreground / whole round, in thousands of cycles. Caps 4 and 16 use runs `c13-*`; cap 8 uses runs `f14c8-*` on fix14, because its early code-then-data cell exposed the race above:

| cap | wake, code then data | early, code then data | early, both lanes |
|---|---|---|---|
| none (24) | 30.2 / 409.4 | 26.4 / 411.9 | 16.7 / 401.2 |
| 16 | 29.7 / 408.5 | 14.6 / 401.0 | 17.2 / 402.4 |
| 8 | 23.2 / 405.7 | 22.4 / 409.1 | 23.4 / 409.6 |
| 4 | 23.3 / 408.1 | 19.6 / 404.9 | 16.3 / 400.5 |

Ping-pong whole rounds stay at 500–512k for every cap. The cap only moves cycles between the incoming and outgoing programs. The whole round stays within 400–412k, so it does not remove the outgoing program's cost, and it stays off by default.

## Replay at near-warm switch cost (BP `f5ddc8552`, 2026-11-27)

`tools/evlog_attr.py` uses a zero-perturbation event log of fills, installs, first uses and evictions. It showed that after fix14 almost every remaining foreground miss was a replayed line evicted before use. In early mode, the replay finished about 55k cycles before the switch. Pseudo-LRU then treats the replayed lines, which nothing has used yet, as old. Two installer changes close the gap: fast scan (`BP_REPLAY_FAST_SCAN`, a one-cycle duplicate scan that cuts an install from about 33 to about 17 locked cycles) and protect-until-first-use (`BP_REPLAY_PROTECT`, one bit per L1 way). Results are from runs `fp18-*` (no markers, delay 160, 3 measured rounds), with cold and warm references measured in the same build:

| benchmark | trigger | switch-in (warm) | whole round | speedup (ideal) | share of ideal gain |
|---|---|---|---|---|---|
| single-direction | early, both lanes | 9.0k (8.0k) | 387.8k | 1.228x (1.229x) | 100% |
| single-direction | early, code then data | 9.0k | 389.3k | 1.223x | 99% |
| single-direction | wake, code then data / both lanes | 13.7k / 13.5k | 393.9k / 393.1k | 1.209x / 1.212x | 93% / 94% |
| ping-pong | wake | 9.2k / 9.9k (6.5k / 6.1k) | 494.1k | 1.216x (1.217x) | 99.9% |
| ping-pong | early | 7.9k / 7.5k | 502.3k | 1.197x | 92% |

Ablation: protect alone (`p19`) reaches the same early switch-in, 9.0k. The outgoing program still pays 5–7k per turn for install lock time, and wake stays at 17.5k. Chaining back-to-back installs (`BP_REPLAY_CHAIN`, `fpc20`) brings ping-pong to 100.3% / 93.3% but leaves single-direction unchanged, so it stays optional.

Limitations, measured:
- The remaining early-mode gap, about 1k cycles, is 6 code lines per switch. They fall outside the recorded footprint, because a 258-line code footprint plus helper code exceeds the 256-entry I table.
- Wake mode installs about 370 lines inside the foreground window. At about 17 locked cycles per I install, that costs about 4.4k cycles of fetch freeze. This is the wake gap.
- Ping-pong early still charges the running side for install lock time (about 9k per round).

## Final replay configuration across memory latency (BP `8ae6263c9`)

The final configuration combines fast scan, protect, chaining (`BP_REPLAY_CHAIN`) and skipping the I-cache installer drain (`BP_REPLAY_ICACHE_NODRAIN`). Runs are `fpn21` at delay 160, and `fn100`/`fn240` with cold and warm references from the same build. All 24 runs pass. Each cell gives switch-in (warm) and the share of the ideal whole-round gain:

| benchmark / trigger | delay 100 | delay 160 | delay 240 |
|---|---|---|---|
| single-direction, early, both lanes | 8.7k (8.0k), 96% | 9.2k (8.0k), 102% | 9.4k (8.0k), 101% |
| single-direction, early, code then data | 8.8k, 99% | 8.9k, 99% | 9.5k, 105% |
| single-direction, wake | 12.1–12.2k, 91–92% | 12.4–12.6k, 90–95% | 13.2–13.4k, 96–97% |
| ping-pong, wake | 9.3k / 9.6k (6.4k / 6.1k), 99% | 8.7k / 9.2k, 102% | 8.5k / 9.1k (6.7k / 6.1k), 105% |
| ping-pong, early | 7.0k / 7.1k, 91% | 7.3k / 7.6k, 94% | 8.3k / 7.3k, 97% |

Revalidated on the frontend-fixed RTL (BP `4e0159bd3`): the I-cache no longer moves a request from TL to TV while an install holds the cache lock. Before this fix, an early IF2 consume could pair the half-instruction at 0x56e with an unrelated BTB-target fetch. The result was an illegal CSR trap that restarted the program, seen only in rare ping-pong wake runs at delays 100/240 (WORK_LOG, 2026-11-27). Runs `tf100`/`tf160`/`tf240` all pass, and every cell is within run-to-run noise of the table above. Pre-fix numbers in this section are therefore kept.

Shares above 100% mean the replay also trimmed misses the outgoing program would have taken in the off reference. With a code footprint that fits the 256-entry I table (`FG_CODE_KIB=7`, runs `fit18`, fast scan + protect), early switch-in is 8.3k vs 7.7k warm (99.5%).

## Wide installer fill (BP `ff3b75ec0`, opt-in `BP_REPLAY_WIDE_FILL`)

The installer writes its buffered line in one cycle, rotated into the 8 way-banked data SRAMs, instead of one 64-bit beat per cycle. This cuts about 7 of the ~12 locked cycles per install. The runs are `wf100`/`wf160`/`wf240`: final configuration plus wide fill, with cold and warm references from the same build, 24/24 PASS. Each cell gives switch-in and its share of the ideal whole-round gain, with the final configuration without wide fill in brackets:

| benchmark / trigger | delay 100 | delay 160 | delay 240 |
|---|---|---|---|
| single-direction, wake (2 cells) | 10.9–11.0k [12.0–12.1k], 93% | 11.2k [12.1–12.4k], 92–98% | 11.7–12.2k [13.2–13.5k], 91–92% [96–100%] |
| single-direction, early (2 cells) | 8.6–8.7k, 100–101% | 9.1–9.3k, 102–104% | 9.6–9.7k, 105–107% |
| ping-pong, wake | 7.9k / 8.2k [8.8k / 9.0k], 102% | 7.8k / 8.3k [8.7k / 8.9k], 105% | 8.0k / 8.5k [8.6k / 9.0k], 106% |
| ping-pong, early | 6.6k / 6.5k [7.0k / 7.3k], 98% [91%] | 7.0k / 7.3k, 99% [95%] | 8.7k / 7.1k, 100% [97%] |

All numbers in this section are native RTL simulation, not board runs. The primary metric is the share of the cold-to-warm switch-in gap that replay closes. It is bounded by 100% and ignores the other program's turn (`tools/summarize.py` "gap"):

| benchmark / trigger | delay 100 | delay 160 | delay 240 |
|---|---|---|---|
| single-direction, wake | 95.0–95.1% | 96.3% | 96.6–97.0% |
| single-direction, early | 98.7–98.9% | 98.5–98.8% | 98.6–98.7% |
| ping-pong, wake (side A / B) | 95.9 / 94.3% | 97.5 / 96.0% | 98.3 / 97.0% |
| ping-pong, early (side A / B) | 99.5 / 98.9% | 99.1 / 97.8% | 97.4 / 98.7% |

The switch-in metric improves in every wake cell, by 1.0–1.5k cycles. The single-direction wake whole-round share at delay 240 does not improve: its background turn measured 533k against 522–527k, which is within the ±6k spread that background turns show across cells of one build. The define-off build is cycle-identical to the final configuration (`gt160` vs `tf160`). The cost is a 512-bit line export from the UCE and a 512-bit rotate and select per L1, so it needs a routed area check before it becomes the default.

Remaining gap to warm, measured or bounded:
- Single-direction wake still pays about 3k cycles (11k vs 8.0k warm). About 370 installs land in the foreground window. Each still holds the I-cache for about 5 cycles (tag-row read, check, invalidate, fill, publish), about 1.9k in all. Its tag-row read also marks the fetch waiting in TL stale, which forces a refetch. An attempt to re-read TL after the lock instead of refetching (`rc160`) passed but made single-direction switch-in worse, 14–18k, so it was reverted.
- Early mode is at or above 100% of ideal, except for the 6 code lines that overflow the 256-entry I table (about 1k cycles when the footprint exceeds it).

# Final configuration (best measured)

Image top `7997d361c` / BlackParrot `a7b509f40`: 1536+1536 retained lines (96 KiB I + 96 KiB D) in 256 sets, per-way shadow-tag filter on both lanes, preserve-on-capture-toggle control, single-thread prefetch16k core, HP0 response delay 160 (about 200-cycle DRAM). Job `20261125T071606Z-7997d361c`: WNS +0.909 ns, WHS +0.035 ns, 49,971 LUT, 133.5/140 BRAM. Kernel29 with patch 0030 (kernel-gated capture) and the timer64 fix. Sessions `board-s15-c1536i-kgate` and `board-s16-c1536i-kgate`; whole-transaction speedup, off cells with no extra system calls:

| workload (bg 64 KiB scan) | off | I only | D only | both | fg latency (both) |
|---|---|---|---|---|---|
| scan 12 KiB | 1.00x | 1.569x [1.550, 1.709] | 1.040x [1.027, 1.053] | 1.812x [1.757, 1.846] / 1.781x [1.701, 1.855] | 2.61x / 2.59x |
| chase 32 KiB | 1.00x | 1.692x [1.648, 1.762] | 1.039x [1.005, 1.066] | 1.791x [1.737, 1.819] / 1.794x [1.752, 1.891] | 2.84x / 2.78x |
| lookup 32 KiB | 1.00x | 1.657x [1.620, 1.785] | 1.037x [1.010, 1.077] | 1.728x [1.687, 1.792] / 1.748x [1.715, 1.820] | 2.43x / 2.52x |

## Equal-area baseline (largest L2 that fits, no store)

The baseline spends BRAM on L2 capacity instead of the store: 512 L2 sets (128 KiB), no retained lines, delay 160. It's job `20261125T193733Z-d2ed33b7a`, top `d2ed33b7a`: WNS +0.591 ns, 43,492 LUT, 114.5/140 BRAM, against 133.5 for the retention image. A 256 KiB L2 would not fit. Earlier "128 KiB"/"256 KiB" images (s21/s22) were invalid, because Vivado never received `BP_ZP_L2_SETS` and they used the default 16 KiB L2 (85.5 BRAM). This baseline was checked through the effective-define line and the BRAM delta. Session `board-s26-l2-128k-baseline` runs off A/A cells, which are flat (0.997–1.016x). The comparison below is on absolute cycles per loop against the retention image's joint-k cells (s15/s16/s23–s25 medians):

| workload | 128 KiB L2 whole | retention whole | speedup | 128 KiB L2 fg latency | retention fg latency | speedup |
|---|---|---|---|---|---|---|
| scan 12 KiB, bg 64 KiB | 725k | 555k | 1.31x | 276k | 141k | 1.96x |
| chase 32 KiB, bg 64 KiB | 658k | 518k | 1.27x | 238k | 109k | 2.18x |
| lookup 32 KiB, bg 64 KiB | 667k | 542k | 1.23x | 241k | 132k | 1.82x |
| scan 12 KiB, bg 256 KiB | 1,618k | 1,520k | 1.06x | 305k | 182k | 1.68x |

The larger L2 recovers about a quarter of the off-cell time, mostly in the background and the switch path. Retention still wins clearly on foreground latency, 1.7–2.2x, and modestly on throughput. The throughput margin shrinks to 1.06x once the background no longer fits in either structure. The retention image uses 19 more BRAM tiles than this baseline, so the comparison favours the baseline's area.

Retaining the background too (`both`, s23) gives 1.884x whole [1.870, 1.918] against the same chip with retention off, the best throughput point, but foreground latency drops to 2.34x (joint 2.70x in the same boot).

## Memory-latency sensitivity (HP0 delay 300, about 340-cycle DRAM)

Same RTL and kernel, only `BP_AXI_RESPONSE_DELAY` 160 → 300. Top `03b676f3b`, job `20261125T090903Z-03b676f3b`: WNS +0.036 ns, WHS +0.023 ns, 50,057 LUT, 133.5/140 BRAM, bit `e10971e708d13edc443c71b6c6ff6ff3a8301ebbe142ab862c4dfccc5f01ee41`. Session `board-s18-c1536i-d300-kgate`. The first attempt, `board-s17`, hit the intermittent boot hang at kernel time 6 s; there was no output for 900 s, then recovery ran. The 300 delay is one point in a sweep, not the headline. About 340 cycles matches a 2–3 GHz core behind a loaded DRAM controller. 200 cycles is the conservative point.

| workload (bg 64 KiB scan) | delay | I only | D only | both | fg latency (both) | off cycles/loop |
|---|---|---|---|---|---|---|
| scan 12 KiB | 160 | 1.569x | 1.040x | 1.812x | 2.61x | 998k |
| scan 12 KiB | 300 | 2.111x [2.022, 2.147] | 1.077x [1.010, 1.101] | 2.230x [2.178, 2.402] | 3.50x | 1937k |
| chase 32 KiB | 160 | | | 1.791x | 2.84x | 915k |
| chase 32 KiB | 300 | | | 2.292x [2.244, 2.521] | 4.13x | 1836k |
| lookup 32 KiB | 160 | | | 1.728x | 2.43x | 938k |
| lookup 32 KiB | 300 | | | 2.268x [2.161, 2.403] | 3.64x | 1862k |
| scan 32 KiB | 160 | | | 1.666x | 2.00x | 1116k |
| scan 32 KiB | 300 | | | 2.127x [2.078, 2.247] | 2.71x | 2177k |

The off baseline roughly doubles, but the retained (on) configuration slows only about 1.5–1.6x, because retained hits are served from on-chip BRAM. The speedup therefore grows with memory latency. A delay-0 floor point has not been built, because of host disk space.

# Headline (1024 lines per side, kernel-gated capture)

Image top `464bfe1f4` / BlackParrot `6b3598d3d` (64 KiB I + 64 KiB D retained, 128 sets, per-way shadow filter), job `20261125T024513Z-464bfe1f4`: WNS +0.388 ns, WHS +0.036 ns, 48,383 LUT, 116.5 BRAM, bit `678eacb92acf495bc04173222e3fca360f8ac1a7144bdd7ef5c076f594e86970`. Kernel29 plus patch 0030, timer64 fix. Sessions `board-s11-c1024-kgate` and `board-s12-c1024-kgate`. Whole-transaction speedup, off cells with no extra system calls:

| workload (bg 64 KiB scan) | off | I only | D only | both |
|---|---|---|---|---|
| scan 12 KiB | 1.00x | 1.516x [1.495, 1.592] | 1.051x [1.026, 1.077] | 1.692x [1.591, 1.770] / 1.653x [1.628, 1.663] |
| chase 32 KiB | 1.00x | 1.644x [1.639, 1.752] | 1.039x [1.003, 1.078] | 1.714x [1.673, 1.771] / 1.704x [1.625, 1.746] |
| lookup 32 KiB | 1.00x | 1.623x [1.609, 1.663] | 1.033x [1.012, 1.058] | 1.671x [1.605, 1.774] / 1.649x [1.625, 1.792] |

Foreground wake-to-done latency improves 2.2–2.7x with both lanes. Foreground-size sweep (both lanes, scan): 12 KiB 1.692x, 32 KiB 1.536x, 48 KiB 1.531x, 64 KiB 1.463x. Instruction retention carries most of the gain. The retained lines are dominated by the Linux futex/scheduler switch path, which only kernel-switch-time gating captures fully.

# Capacity ceiling: 1536 lines per side (96 KiB I + 96 KiB D)

Image top `9709edeaa` (256 sets, 6-way), job `20261125T050849Z-9709edeaa`: WNS +0.726 ns, WHS +0.023 ns, 48,904 LUT, 133.5/140 BRAM (the device's BRAM limit), bit `c7b9bff89432314ebecd87ea0a83552917b358aec3e68754d6f4fcde9325fd11`. Kernel-gated, sessions `board-s13-c1536-kgate` (two cases, then an errant controller write ended it) and `board-s14-c1536-kgate`:

| workload (bg 64 KiB scan) | off | I only | D only | both | fg latency (both) |
|---|---|---|---|---|---|
| scan 12 KiB | 1.00x | 1.588x [1.563, 1.680] | 1.036x [1.015, 1.115] | 1.744x [1.715, 1.840] | 2.51x |
| chase 32 KiB | 1.00x | | | 1.793x [1.753, 1.880] | 2.92x |
| lookup 32 KiB | 1.00x | | | 1.733x [1.680, 1.799] | 2.59x |

Foreground size (both lanes, scan): 12 KiB 1.744x, 32 KiB 1.679x, 64 KiB 1.596x, 96 KiB 1.448x.

Capacity scaling (kernel-gated, both lanes, whole):

| lines per side | scan 12 KiB | chase 32 KiB | lookup 32 KiB |
|---|---|---|---|
| 768 | 1.579x | 1.624x | 1.559x |
| 1024 | 1.692x / 1.653x | 1.714x / 1.704x | 1.671x / 1.649x |
| 1536 | 1.744x | 1.793x | 1.733x |

# FPGA/Linux application results

Image: top `1eb904204` / BlackParrot `13c71ade6`, single-thread `prefetch16k` (16 KiB L2), 256+256 retained lines in 64 sets, HP0 response delay 160 (about 200-cycle DRAM latency), observer off. Routed job `20261124T201838Z-1eb904204`: WNS +0.763 ns, WHS +0.018 ns, 47,493 LUT, 94.5 BRAM. Bitstream SHA-256 `83f559229d560a62ff868f7c5d6606d008464461578b3a0fe586a687aa753553`. Linux: kernel29 with the timer64 firmware fix (NBF `5e6343cf…`), FCLK0 set to 50 MHz (core 20 MHz), controller `6caf` with the stdin EOF fix.

Benchmark: `linux-tests/scheduler_retained_fgbg_benchmark.c`. A foreground process runs one request per turn over its working set; a background process scans 64 KiB per turn; they alternate through a futex. Off and on cells issue identical `prctl` calls (mask 0 vs the policy mask), alternate in ABBA order, and are checked by checksums. Speedups are medians of per-repeat paired off/on ratios with min/max in brackets. "Whole" is the complete fg+bg transaction time; "fg latency" is background yield → foreground request complete.

Session `board-s03` (48 loops, 8 warmup, 4 repeats, fg 12 KiB):

| foreground | policy | whole | fg latency | fg request |
|---|---|---|---|---|
| scan | D only | 1.041x [1.019, 1.058] | 1.124x | 1.627x |
| scan | I only | 1.149x [1.147, 1.205] | 1.195x | 0.829x |
| scan | joint | 1.231x [1.207, 1.326] | 1.485x | 1.634x |
| chase | joint | 1.210x [1.181, 1.239] | 1.368x | 1.229x |
| lookup | joint | 1.220x [1.174, 1.255] | 1.386x | 1.065x |

Session `board-s04` (independent boot, same settings):

| foreground | policy | whole | fg latency | fg request |
|---|---|---|---|---|
| scan 12 KiB | joint (replication) | 1.243x [1.227, 1.297] | 1.487x | 1.778x |
| scan 12 KiB | I capture also during bg (`iall`) | 1.047x [1.026, 1.075] | 1.027x | 1.032x |
| scan 12 KiB | joint, I capture also during bg | 1.101x [1.085, 1.140] | 1.151x | 1.428x |
| chase 12 KiB | joint, I capture also during bg | 1.069x [1.037, 1.098] | 1.095x | 1.444x |
| parse 12 KiB | joint | 1.179x [1.175, 1.210] | 1.252x | 1.062x |
| scan 4 KiB | joint | 1.286x [1.256, 1.339] | 1.718x | 4.036x |
| scan 8 KiB | joint | 1.238x [1.211, 1.277] | 1.484x | 1.661x |
| scan 16 KiB | joint | 1.202x [1.163, 1.250] | 1.318x | 1.167x |

Per-task gating is essential on both lanes: letting the background capture instructions loses most of the gain. The gain shrinks as the foreground grows because foreground lines and captured kernel lines share the 256-line store; a 768-line-per-side candidate (top `143aa29eb`) is building for a capacity sweep.

Session `board-s05` (third boot): scan D 1.025x [1.013, 1.073], scan I 1.153x [1.126, 1.169], chase joint 1.235x [1.207, 1.342], lookup joint 1.194x [1.176, 1.220]. Background size with a 12 KiB scan foreground and joint retention: 32 KiB 1.268x [1.220, 1.356], 64 KiB 1.231/1.243x, 128 KiB 1.180x [1.146, 1.218] whole. Foreground latency stays about 1.4x; the whole-transaction gain shrinks as the background's share of time grows.

## Larger store: 768 lines per side (48 KiB I + 48 KiB D)

Image top `143aa29eb` (same RTL, 768+768 lines in 128 sets), job `20261124T231154Z-143aa29eb`: WNS +0.630 ns, WHS +0.013 ns, 48,338 LUT, 110.5 BRAM, bit `a871edc404563bff5da776738cbcc019b3ec9ab80d218424b45ca024861a7c9d`. Sessions `board-s07-c768` and `board-s08-c768` (`board-s06-c768` hit the intermittent transfer stall and recovered; no data).

| foreground (bg 64 KiB scan) | policy | whole | fg latency | fg request |
|---|---|---|---|---|
| scan 12 KiB | joint | 1.631x [1.542, 1.655] / 1.656x [1.597, 1.671] | 2.35x / 2.52x | 2.21x / 2.93x |
| scan 12 KiB | I only | 1.448x [1.377, 1.472] | 1.650x | 1.028x |
| scan 12 KiB | D only | 1.072x [1.047, 1.090] | 1.190x | 1.662x |
| scan 16 KiB | joint | 1.587x [1.557, 1.664] | 2.279x | 2.314x |
| scan 24 KiB | joint | 1.530x [1.494, 1.600] | 1.967x | 1.607x |
| scan 32 KiB | joint | 1.522x [1.447, 1.540] | 1.773x | 1.377x |
| scan 32 KiB | I only | 1.373x [1.365, 1.457] | 1.490x | 1.015x |
| scan 32 KiB | D only | 1.070x [1.057, 1.131] | 1.112x | 1.283x |
| scan 48 KiB | joint | 1.404x [1.377, 1.502] | 1.506x | 1.188x |
| chase 32 KiB | joint | 1.555x [1.510, 1.566] / 1.528x [1.513, 1.624] | 2.20x / 2.20x | 1.77x / 2.26x |
| lookup 32 KiB | joint | 1.551x [1.483, 1.627] | 2.202x | 1.813x |
| parse 32 KiB | joint | 1.441x [1.393, 1.470] | 1.483x | 1.281x |

Capacity matters even for a 12 KiB foreground (joint 1.23x → 1.63–1.66x): the store must hold the kernel switch path's code and data as well as the foreground's lines, and the instruction side carries most of the gain. A 1024-line-per-side build (top `f8dc8313e`) is next.

## Kernel-gated capture (no per-turn system calls)

Kernel patch `kernel-gate/0030-retained-owner.patch` on kernel29 (built in a copy of the kernel29 tree with the same banner; NBF SHA-256 in `kernel-gate/nbf.sha256`, with the timer64 fix). `prctl(PR_BP_RETAINED_OWNER, enable, capture)` registers the calling task. `context_switch()` writes CSR 0x5c2 with capture on when switching to the owner and capture off when switching away, without changing lane enables. Policies with `-k` register the foreground once per on cell; off cells make no extra system calls, so this is the cleaner baseline.

768-line image, session `board-s09-c768-kgate`:

| foreground (bg 64 KiB scan) | policy | whole | fg latency | fg request |
|---|---|---|---|---|
| scan 12 KiB | joint, kernel-gated | 1.579x [1.520, 1.653] | 2.180x | 1.860x |
| scan 12 KiB | joint, userspace-gated (same boot) | 1.656x [1.614, 1.734] | 2.554x | 2.484x |
| scan 12 KiB | I only, kernel-gated | 1.527x [1.502, 1.608] | 1.899x | 1.527x |
| scan 12 KiB | D only, kernel-gated | 1.031x [0.993, 1.051] | 1.068x | 1.082x |
| scan 32 KiB | joint, kernel-gated | 1.478x [1.437, 1.561] | 1.694x | 1.389x |
| chase 32 KiB | joint, kernel-gated | 1.624x [1.585, 1.647] | 2.307x | 2.236x |
| lookup 32 KiB | joint, kernel-gated | 1.559x [1.513, 1.611] | 2.186x | 2.078x |

The retained configurations run at the same absolute speed under either gating (about 620k vs 625k cycles/loop for scan 12 KiB). The userspace ratio is higher only because its off cell also pays two prctl calls per turn. Kernel gating needs no application changes and improves the instruction-only case (1.53x vs 1.45x).

For comparison, the old global always-capture policy on the deployed image measured 0.913x (D) and 0.898x (joint) on scan 32 KiB.

Interpretation (supported by the data, not separately traced): the instruction gain comes mostly from retained kernel code on the futex wake/switch path, which both tasks execute. That's why I-only improves the whole transaction more than the foreground's own request.

Known limitation: the intermittent Linux console stall (OpenSBI self-deadlock on the kernel stack pointer) also occurs on this fresh, single-thread image; session `board-s01` hit it during guest transfer. The 22-command transfer used since then has not stalled. Every accepted case completed with checksums, normal exit and `CORE PASS`.

# Native RTL simulation (mechanism)

Full black-parrot-example Verilator model, same RTL, bare metal. See `d160-*` directories.

- Foreground/background scans, delay 160: gated D capture gives 4.3–4.9x foreground speedup for 4–16 KiB, about 45 cycles per retained line vs about 211 from DRAM; the old always-capture policy gives 0.99x.
- 12 KiB code + 12 KiB data: D 1.75x, I 1.76x, joint 5.49x foreground; warm-cache ceiling 12.2x.
- Modeled kernel switch path: userspace-gated joint 1.81x, kernel-gated joint 3.68x foreground (warm ceiling 12.5x).
- The single-thread configuration is cycle-identical to the two-thread core on these programs.
- A restore walker that pushes retained lines into L1 at resume (branch `wip/retained-restore-walker-20261124`) did not help: the L1 installer needs an exclusive cache lock and drops lines whenever a demand request is resident. The I-side install path also corrupted instruction state in retained builds.

## Apples-to-apples: full-data store vs address replay (board, 2026-11-30)

The same Linux workload ran on both images: foreground 12 KiB scan, background 64 KiB scan, 48 loops, 4 ABBA repeats. Each image runs its own kernel (store `k30-timer64`, replay `k33-bpfilt`). The warm partner is 1 KiB. Foreground latency is in cycles per round (background yield to foreground request done). Sessions are `board-a2a-store` and `board-a2a-replay`.

| image | cold (bg 64 KiB) | with mechanism | warm partner, no mechanism | warm partner + mechanism |
|---|---|---|---|---|
| full-data store `7997d361c` (1536+1536 lines) | 369k | 138k (2.67x) | 269k | 67k |
| address replay r10 `0475cc64a` | 355k / 388k | sdrain+ks 342k (1.04x), switch+ks 308k (1.26x, n=1) | not reached (froze) | — |

- **The store also removes cost that a warm switch still pays.** On Linux, even an idle partner leaves ~200k cycles of switch-in misses (269k vs 67k on the store image). The store holds the whole kernel switch path in its 1536 I lines, so its "cold" result (138k) is about half of the no-store warm switch.
- **Replay removes the user-data misses but not the kernel code misses.** Foreground work goes from 121.6k to 45.5k cycles, with D misses per round 245 → 60. But the latency window still shows ~764 I misses per round (784 with replay off), and ~1230 L2 misses. The kernel I-side code table is static and holds 256 lines, far below the ~700+ kernel code lines that miss each round.
- **Freeze:** the replay session froze in `switch+ks` after about 7 minutes (detector: minstret stalled). That is the eighth freeze, and r10 cannot localize it.
- **Next:** the per-phase stamps (kernel 0034, `board-phase-r10`) attribute those I misses to the wake, scheduler, switch or return phase.

## Switch-in phase breakdown (board, kernel 0034 phase stamps, r10)

Per matched round: cycles / I / D / L2 misses. `wake` is the background's futex wake up to the foreground's wakeup. `tosw` is the rest of the background's turn up to `context_switch`. `sw` covers context_switch up to `__switch_to`, including the trigger and drain. `ret` runs to the foreground's user code. `work` is the foreground request. Session `board-phase-r10` ran the debug kernel config, foreground 12 KiB, background 64 KiB.

| cell | wake | tosw | sw | ret | work |
|---|---|---|---|---|---|
| warm partner (bg 1 KiB) | 84k / 241 / 37 | 105k / 321 / 36 | 5k | 17k / 44 / 14 | 142k / 282 / 178 |
| cold (replay off) | 98k / 262 / 98 | 129k / 358 / 87 | 6k | 42k / 102 / 38 | 142k / 225 / 257 |
| sdrain+ks | 116k / 286 / 142 | **242k / 548 / 281** | 9k | 39k / 84 / 51 | **48k / 93 / 64** |
| wake+ks | 100k / 261 / 102 | **254k / 529 / 361** | 7k | 48k / 95 / 69 | **28k / 49 / 36** |

- **Replay works for the foreground's data.** Work drops from 142k to 28–48k, which beats the "warm partner" cell (142k): on Linux the warm partner still evicts the working set. The drain costs only about 3k.
- **The loss is in the background's path before the switch.** `tosw` grows by 110–125k, with about 190 more I and 190 more D misses per round. It runs before the trigger. Suspect: replay-protect pins replayed lines, including the 256-line static code prefix, until first use, which shrinks the cache left for the background's kernel path. Test: data-only modes 19/20 (kernel 0036, `board-k36-r10`).
- **The kernel was a debug build** (`DEBUG_PAGEALLOC`, `DEBUG_VM`, `DEBUG_SPINLOCK`/`MUTEXES`/`ATOMIC_SLEEP`, `DEBUG_LIST`, `RCU_EQS_DEBUG`, `SCHED_DEBUG`). Even warm, it spends about 200k cycles and about 550 I misses per switch-in. Kernel 0035 turns those options off and keeps the production hardening (stack protector, VMAP_STACK). Session: `board-k35-r10`.

### Non-debug kernel (0035, `board-k35-r10`, image r10)

Foreground latency per round, background 64 KiB scan; the warm partner is 1 KiB.

| fg | warm | cold | replay | gap closed |
|---|---|---|---|---|
| 12 KiB | 218–228k | 305–310k | switch+ks 253k; sdrain+ks 266k | 70%; 51% |
| 8 KiB | 147–155k | 281k | sdrain+ks 215k | 51% |

- Turning off the debug options cuts the warm switch-in by about 80k cycles (12 KiB: 306k → 223k).
- **Replay makes the foreground work fully warm.** 12 KiB: 26k vs 115k cold; 8 KiB: 8k vs 101k.
- **The remaining loss is the background's pre-switch path.** `tosw` grows by 58k (12 KiB) and 25k (8 KiB), and `wake` by about 12k, with more I and D misses. Without that regression, 12 KiB replay would be about 196k, below the warm switch (223k).

### Background-path regression: what it is not (board, kernels 0036/0037)

- **It is not the kernel code prefix.** Data-only modes 19/20 (no `0x5c0` trigger, no follow bit) show the same `tosw` growth: +57k vs +51k for 12 KiB (`board-k36-r10`).
- **It scales with the replayed data footprint** (`board-k36b-r10`, data-only sdrain+ks). `tosw` grows by +5k at 1 KiB, 0 at 4 KiB, and +62–66k at 12 KiB. Background work grows by +30k, +21k and +70–94k.
- **It is not replay spilling into the background's turn.** The data-replay status is idle after the drain in 0/69 rounds and when the foreground leaves in 0/69 rounds. Without a drain (dswitch), 15/61 rounds are busy after the switch (`board-k37-r10`). The cost is a lasting cache-state effect of installing about 200 lines. It costs the background's own kernel path about 76–119 more I misses and about 90 more D misses, even with no instruction replay.
- Up to 4 KiB, replay is a clean win: 4 KiB goes 242–252k → 195–209k with no background cost.

## Board: symmetric ping-pong on the non-debug kernel (k38, dyn23, session board-k38-pp)

Both processes replay at each switch (`+sym`); on=0 is the cold run of the same cell, n=4 runs each.
Warm reference is `base+sym` with an 8 KiB foreground and a 1 KiB partner (nearly nothing evicted).
`whole` is the full ping-pong round (both switches + both requests); `fg_lat` is one-sided switch-in.

| cell (fg/bg KiB) | whole cold | whole replay | speedup | fg_lat cold | fg_lat replay | fg_work cold → replay |
|---|---|---|---|---|---|---|
| dsdrain+ks 8/8 | 461.9k | 314.0k | 1.47x | 210.3k | 139.4k | 66.7k → 8.0k |
| sdrain+ks 8/8 | 488.4k | 356.1k | 1.37x | 236.5k | 165.9k | 102.1k → 12.1k |
| dsdrain+ks 4/4 | 286.7k | 284.4k | 1.01x | 125.0k | 126.0k | 17.7k → 1.7k |
| warm ref base 8/1 | 295.2k | — | — | 146.5k | — | 29.6k |

At 8/8 data-only replay brings the whole round to within 6% of the warm reference (gap closed ~88%)
and the switch-in latency to the warm level. At 4/4 the request becomes warm but the background's
tosw phase grows (+21k), cancelling the gain: same signature as the one-sided 12 KiB loss, being
localized with the r13 miss log. No freeze in this session.

## Board: one-sided vs ping-pong at equal sizes (k38, r10 image, dyn23, session board-k38-1v2)

No thrash (the previous benchmark build). Per-round medians, cold → replay. `base+sym 12/1` runs identical code in on and off (no replay calls), so its 5% e2e / 7% switch difference is run-to-run noise.

| cell (fg/bg KiB) | e2e | fg_lat (one switch-in) | work (fg+bg) | switch (whole - work) |
|---|---|---|---|---|
| one-sided dsdrain+ks 8/8 | 1.06x | 219k→172k 1.27x | 1.65x | 0.89x |
| one-sided dsdrain+ks 12/12 | 1.00x | 267k→195k 1.37x | 1.36x | 0.82x |
| ping-pong dsdrain+ks+sym 12/12 | 1.08x | 267k→221k 1.21x | 3.78x | 0.71x |
| ping-pong dsdrain+ks+sym 8/8 (board-k38-pp) | 1.47x | 210k→139k 1.51x | 10.3x | 1.05x |
| noise: base+sym 12/1 | 0.95x | 0.98x | 1.03x | 0.93x |

At equal sizes, one switch-in improves 1.2-1.5x whether one or both sides replay. The earlier one-sided losses come from the 64 KiB outgoing process, not from being one-sided. The Linux switch path grows with the replayed footprint (12/12 ping-pong: +127k per round), absorbing most of the request savings; at 8/8 it does not. Without thrash these cells are not fully cold (8/8 fits in L1), so later cells use `+th256`.

## Board: full thrash on every turn (`+th256`, k38, r10 image, dyn25, session board-k38-th256)

Every process, after its request, reads 256 KiB of private data and runs a 64 KiB code sled, so L1 I, L1 D and the 16 KiB L2 hold nothing useful at any switch; thrash time is excluded from all numbers. Ideal request time is `solo` (the same request back to back): 665 cycles at 8 KiB, 990 at 12 KiB. Ideal `fg_lat` = cold fg_lat - (cold request - solo).

| cell (fg/bg KiB) | request cold → replay | request gap closed | fg_lat cold → replay (ideal) | fg_lat gap closed | e2e |
|---|---|---|---|---|---|
| ping-pong dsdrain+ks+sym 8/8 | 111.5k → 14.7k | 87% | 332k → 259k (222k) | 66% | 1.21x |
| one-sided dsdrain+ks 8/8 | 107.3k → 15.1k | 86% | 332k → 257k (225k) | 70% | 1.05x |
| one-sided dsdrain 12/12 | 142.1k → 21.5k | 85% | 362k → 324k (221k) | 27% | 0.94x |
| ping-pong dsdrain+ks+sym 12/12 | 132.2k → 43.5k | 67% | 352k → 331k (220k) | 16% | 1.05x |

Phases (cold → replay): the background's pre-switch path (tosw) grows 98k → 135k at 8/8 and 109k → 152k (dsdrain) / 104k → 200k (+ks) at 12/12, even though both runs start from fully thrashed caches. At 8/8 that growth (+36k) is essentially the whole remaining fg_lat gap. Since cache contents before the switch are identical in both runs, the growth is not replay evicting useful lines; it is something replay does during or around that window, to be localized with the miss log (r14).

## Board: kernel k40, replay once per wakeup (session board-k40, r10 image, dyn29)

k39 and earlier fired the switch-mode replay (modes 16/17/19/20) on every switch-in of the task, including the ~2.5 involuntary switch-ins per round from preemption: the kernel's trigger count was 3.5-3.7 per round (board-k38-hooks). k40 (`kernel-0040-replay-once-per-wakeup.diff`) arms the task in try_to_wake_up and replays only on the next switch-in: exactly 48 triggers per 48 rounds in every cell. `+th256` thrashes all caches each turn; ideal fg_lat = cold fg_lat - (cold request - solo request); solo is 666 (8 KiB) / 986 (12 KiB) cycles.

| cell (fg/bg KiB) | e2e k38 → **k40** | fg_lat cold → replay (ideal) | fg_lat gap closed | net (whole - cold bg request) |
|---|---|---|---|---|
| ping-pong dsdrain+ks+sym 8/8 +th256 | 1.21x → **1.28x** | 346k → 259k (238k) | 80% | 1.36x |
| ping-pong dsdrain+ks+sym 12/12 +th256 | 1.05x → **1.21x** | 372k → 294k (237k) | 58% | 1.28x |
| one-sided dsdrain 12/12 +th256 | 0.94x → **1.07x** | 363k → 313k (227k) | 36% | 1.09x |
| one-sided dsdrain 12/64 (no thrash) | 0.92x → **1.03x** | 295k → 247k (181k) | 42% | 1.05x |
| base 12/12 +th256 (noise) | — | 362k → 368k | — | 1.00x |

No cell regresses end to end any more. Remaining gap: the background's pre-switch path (tosw) still grows 21-78k with replay on (D misses roughly double), and the fg request is 12-42k instead of 0.7-1k at 12 KiB with `+ks`. These are the next targets (miss log r15 on k40).

**Correctness limitation (board):** every recorded freeze (switch_mm+6) and guest errant store (0x1739b8, 0x173d38, 0x1fffd8) happened in a mode with I-cache code replay (switch, sdrain, joint). None happened in the data-only modes (dswitch, dsdrain), which have run in every session since k36. The headline numbers above use data-only replay; I-cache code replay has an open hazard and is not part of the result.
