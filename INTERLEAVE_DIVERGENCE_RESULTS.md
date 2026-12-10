This document records the divergent-lookup and isolated-tenant interleaving experiments that extend the Nano comparison. It states each benchmark's question, the matched schedules, the simulator results, and what remains to be measured on the board, so the interleaving claim can be judged against the strongest software baselines.

# Hardware-context interleaving: divergence and isolation

## Questions

1. Do hardware contexts still beat the strongest software schedules when
   lookups diverge (unequal chain lengths), where lockstep batching suffers?
2. Do hardware contexts provide memory-level parallelism *across isolation
   boundaries*, where software interleaving cannot run without a trusted
   aggregator or a kernel switch per miss?

## Benchmarks

`testing/mt_chain_probe_benchmark.c` — 48 chained-hash probes, one cold
64-byte line per node, chain lengths drawn from a gamma distribution with
mean 8 and CV 0 / 0.5 / 1.0 / 1.5 (equal total work per dataset). Schedules:
hardware contexts with refill, group batch (lockstep), AMAC (rolling refill),
C++20 coroutines with direct transfer and refill, serial prefetch, serial
demand. Request metadata and worker stacks are warmed; chain nodes are cold.

`testing/mt_tenant_probe_benchmark.c` — 8 tenants, each with one private 4 KiB
page at the same virtual address in its own Sv39 address space and ASID; only
a scheduler page is shared. Every tenant has one request outstanding.
Schedules: hardware contexts (one per tenant), run to completion (isolation,
no overlap), and a minimal M-mode software switch per miss (register
save/restore and ASID-tagged SATP write without a TLB flush), which bounds any
kernel's switch cost from below. TLB entries and page-table lines are warmed
first; chain nodes stay cold.

## Results (Verilator, 200-cycle pipelined AXI read latency, queue depth 10)

Divergent probes, 8 workers, cycles (ratio to hardware contexts):

| CV | Hardware contexts | AMAC | Group batch | C++20 coroutines |
|---|---|---|---|---|
| 0 | 12,648 | 15,216 (1.20x) | 13,903 (1.10x) | 21,918 (1.73x) |
| 0.5 | 14,324 | 17,040 (1.19x) | 21,924 (1.53x) | 23,492 (1.64x) |
| 1.0 | 13,900 | 16,590 (1.19x) | 30,342 (2.18x) | 23,014 (1.66x) |
| 1.5 | 18,125 | 20,509 (1.13x) | 37,735 (2.08x) | 25,852 (1.43x) |

Hardware-context mean request latency stays ~1,990 cycles across all CVs;
AMAC is ~2,440. Without the per-worker unlink fence the hardware stream could
hang (a stale ring successor re-entered a parked worker); with the fix it
passes without any debug instrumentation (12,317 / 17,837 cycles at CV 0 / 1.5).

Latency sensitivity (CV 0.5, 8 workers), cycles:

| Read latency | Hardware contexts | AMAC | AMAC / hardware |
|---|---|---|---|
| 80 | 12,355 | 16,340 | 1.32x |
| 200 | 14,324 | 17,040 | 1.19x |
| 320 | 20,071 | 20,540 | 1.02x |
| 320, 10 workers | 17,479 | 18,742 | 1.07x |

The hardware advantage is low per-request overhead: it is largest when
latency is short and vanishes at 320 cycles, where 8 workers and 10
outstanding-request slots bound both schedules. Long-latency gains need more
contexts or request slots, not only a cheaper switch.

Isolated tenants (8 tenants, 6 requests each), cycles. TLB reach covers
every tenant: `BP_ASID_WIDTH=4 BP_DTLB_ELS_4K=16 BP_ITLB_ELS_2M=16
BP_DTLB_ELS_2M=16`. Each tenant's hot lines are staggered across D-cache sets
(data +64 B, stack -32 B per tenant). The software schedules are timed after a
warm-up that enters every tenant once. Hardware contexts are timed after 1
("cold") or 2-3 ("warm") untimed rounds through every context:

| Schedule | Chain 8 | vs HW cold / warm | Chain 4 | vs HW cold / warm |
|---|---|---|---|---|
| Hardware contexts, cold (1 pre-round) | 69,350 | — | 67,369 | — |
| Hardware contexts, warm (2 / 3 pre-rounds) | 50,420 / 53,677 | — | 45,133 (2) | — |
| Software switch per miss (minimal M-mode) | 127,548 | 1.84x / 2.38-2.53x | 85,910 | 1.28x / 1.90x |
| Run to completion | 128,992 | 1.86x / 2.40-2.56x | 86,956 | 1.29x / 1.93x |

A software switch per miss gains nothing over not overlapping at all; only
hardware contexts overlap misses across address spaces. The result holds at
both chain lengths. The software rows barely moved when the layout was
staggered (127,861 -> 127,548), while hardware contexts gained 26% (93,796 ->
69,350): the unstaggered layout penalized the schedule that keeps eight
tenants' lines live at once. The minimal M-mode switch is a lower bound on a
real kernel's switch; under seL4 a switch per miss costs a kernel round trip
(thousands of cycles on this core, see the seL4 RPC results), so real software
isolation is further behind.

Cold-start cost. A timeline trace with one pre-round shows the pre-round
hand-offs themselves are fast (~80 cycles), but each context's first resume
in the timed region pays ~3,250 cycles once (an I-cache miss of ~1,240 cycles,
then a ~2,000-cycle stall over three instructions). Later hand-offs cost ~11
cycles. A second pre-round removes most of this; a third does not improve
further (run-to-run spread ~3k cycles). The switch-only control after 2-3
pre-rounds is 12,169-17,586 cycles regardless of hand-off count (192 or 384),
i.e. ~10k of fixed cost remains in every hardware row, which makes the warm
ratios conservative too.

Cross-address-space switch cost. The first tenant runs (106,749 / 150,361 /
152,187 cycles) left the 2M data TLB at its default of 2 entries. The shared
scheduler megapage needs one entry per tenant (BlackParrot has no global
pages), so 8 tenants thrashed it and nearly every cross-ASID hand-off took a
page walk: the switch-only control cost ~224 cycles per hand-off. With 16
entries it costs ~149 (57,125 cycles / 384 hand-offs) against ~64 when every
context shares one address space (24,632). Trace instrumentation
(`BP_TENANT_TRACE`) shows the remainder is neither TLB nor cache: zero ITLB
misses in both modes and only 14 more I-cache misses (18 vs 4) over the run.
Note the same-address-space control is also optimistic: all its contexts share
one stack.

Steady-state switch cost (cycle timeline trace of every hand-off, 8 tenants):
after each tenant's first entry, a hardware hand-off costs 11.37 cycles across
address spaces versus 11.34 within one (369 hand-offs each; median 12, max 28).
The entire switch-only gap is one-time: the first entry into each of tenants
1-8 costs ~3,250 cycles (cold state in that ASID), paid once per tenant.
**Hardware contexts switch between isolated address spaces at no steady-state
penalty.**

Layout sensitivity (resolved). Before staggering, every tenant's hot fields
sat at the same page offset; since one L1 D-cache way is exactly 4 KiB, all
tenants shared the same sets, and chain length 4 gave inconsistent totals
(software switch 315,042). The staggered layout above gives consistent results
at both chain lengths.

## Physical board (PYNQ-Z2, +160-cycle HP0 response delay)

Route: top `fpga/nano-delay160` `2d5f5b3fc` (exact Nano top `65f30750` plus a
static 160-cycle HP0 read/write-response delay) with BlackParrot `6c79a4210`,
`e_bp_unicore_zynqparrot_prefetch5_cfg` (2 resident banks, 10 logical
contexts, 5 detached-prefetch slots), job `20261208T065124Z-2d5f5b3fc`,
WNS +1.304 ns, bit SHA-256 `6084cbe8…`. Every image reports `CORE PASS` and
`BSG PASS`; checksums match across schedules. Raw rows:
`results/board-nano-delay160.csv`.

Nano lookup, N=5 (11 useful nodes per lookup), cycles:

| Schedule | Native board latency | +160 cycles |
|---|---|---|
| Serial demand | 3,830 | 21,059 |
| Serial prefetch | 2,169 | 10,973 |
| Fixed batch | 1,035 | 2,791 |
| Hardware contexts | 1,720 | **2,360** |
| Direct C++20 coroutine | 3,270 | 3,278 |
| Switch-only control | 751 | 751 |

At native board latency the explicit batch beats hardware contexts by 1.66x;
in the +160-cycle regime (the latency class of a far-memory or CXL-attached
tier) the order reverses and hardware contexts are fastest: 1.18x over batch,
1.39x over the direct coroutine, 4.65x over serial prefetch and 8.9x over
serial demand. The unchanged switch-only control confirms the delay affects
only memory responses.

Divergent chain probes, 5 workers (capacity of this route's 5 prefetch
slots), cycles (ratio to hardware contexts):

| CV | Hardware contexts | AMAC | Group batch | C++20 coroutines |
|---|---|---|---|---|
| 0.5 | 16,774 | 18,099 (1.08x) | 27,455 (1.64x) | 28,108 (1.68x) |
| 1.5 | 20,647 | 22,043 (1.07x) | 40,568 (1.96x) | 31,476 (1.52x) |

The board reproduces the simulator ordering: hardware contexts lead every
software schedule; lockstep batching degrades with divergence; AMAC is the
closest competitor. The two route attempts before this one missed timing in
the back-end aux-pipe retiming chain under `Area_Explore` (placement variance
at ~95% LUTs); the accepted route uses the replay endpoint's
`Performance_ExplorePostRoutePhysOpt` implementation flow.

Isolated tenants on the board, 2 tenants (the route's 1-bit ASID and
two-entry 2M TLBs allow two), 6 requests × 8 nodes each, 2 untimed hardware
pre-rounds, ASIDs 0 and 1, cycles. All images `BSG PASS` with matching
checksums; logs `logs/board-tenant2-r1`:

| Schedule | Cycles | vs hardware |
|---|---|---|
| Hardware contexts | 10,592 | — |
| Run to completion | 20,044 | 1.89x |
| Software switch per miss (minimal M-mode) | 22,961 | 2.17x |
| Switch-only control, cross-ASID / same AS | 3,182 / 1,222 | — |

With two tenants the overlap is capped at 2x; hardware contexts reach 1.89x
over run to completion, while a software switch per miss is slower than not
overlapping at all, as in simulation.

## Limits and next steps

- The board route has five prefetch slots, so board rows use 5 workers; the
  simulator rows use 8 workers and queue depth 10.
- The 8-tenant experiment is simulator-only: it needs ASID width >= 4 and TLB
  reach for the tenants (`BP_ASID_WIDTH=4 BP_DTLB_ELS_4K=16 BP_ITLB_ELS_2M=16
  BP_DTLB_ELS_2M=16`); the board route supports 2 tenants. BlackParrot has no
  global-page support, so shared code costs one ITLB entry per tenant.
- The ~3,250-cycle first-resume cost per hardware context and the residual
  ~10k fixed cost are not yet attributed in RTL; both count against hardware
  contexts in every ratio above.

## Board-sized tenant configurations and a cancelled-switch FE bug (2026-12-10)

Full-core Verilator, 200-cycle AXI read latency, two resident slots, ten logical contexts, two untimed pre-rounds, page-restricted tenant benchmark from `experiment/tenant-asid-acceptance`. Every passing run produced the reference checksum.

| Tenants | ASID bits | 4 KiB D-TLB | Prefetch entries | HW contexts | SW switch / miss | Serial | HW vs SW / serial |
|---|---:|---:|---:|---:|---:|---:|---|
| 8 | 4 | 16 | 10 | 47,190 | 130,714 | 132,155 | 2.77× / 2.80× (Codex) |
| 8 | 3 | 16 | 10 | 47,190 | 130,714 | — | 2.77× |
| 8 | 3 | 16 | 8 | 47,190 | — | — | — |
| 8 | 3 | 16 | 5 | 476,497 | 1,359,217 | — | both ~10× slower |
| 8 | 3 | 8 | 10 | 209,266 | 327,803 | — | D-TLB thrash |
| 4 | 2 | 8 | 5 | **33,529** | **75,058** | **75,643** | **2.24× / 2.26×** |

Eight tenants need three ASID bits, two D-TLB entries each and at least eight detached prefetch entries; with five entries every mode slows about tenfold. The +160-cycle board image uses five entries at 95.6% LUTs, so the 8-tenant configuration is unlikely to fit. Four tenants fit the board endpoint with only a 2-bit ASID.

**RTL bug.** Before the fix, the 4-tenant hardware run took an instruction page fault (mcause 0xc) at the M-mode trap entry, at the same cycle for every ASID width, TLB size and prefetch count. A launched resident context switch loads the target's privilege, translation enable and ASID into the FE shadow registers. When a different redirect commits instead, the director cancels it with a resume redirect that did not update that state, so the cancelling `ecall` fetched its handler as U-mode with translation on. An ordinary cancel would also keep fetching under the target tenant's ASID. BlackParrot `45042bbb4` (branch `experiment/interleave-cancel-shadow-state`, on `b809bbae4`) sends the committed state with the cancel and lets resume redirects update the FE shadow registers. The 4-tenant run then passed, and the 8-tenant regression stayed at 47,190 cycles. The seL4 RTL branch `experiment/sel4-rpc-retarget` contains the same cancel path and still needs the port.

Board route `fpga/tenant4-delay160` (`2f21cc335`, 2-bit ASID on the +160 prefetch5 endpoint) is queued behind the seL4 resume route.
