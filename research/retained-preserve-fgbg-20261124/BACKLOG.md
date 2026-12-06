# Replay experiment backlog

This is the prioritized queue of experiments for the Linux context-switch replay work. Sim items run continuously through `tools/simq.sh`, including while FPGA routes and board sessions are in flight. Board items are serialized and run one image at a time. Results go to `WORK_LOG.md`; an item leaves this list once it is done or explicitly dropped.

Goal: 12/12 thrashed ping-pong round as close to warm as possible, robust across boots. Best board: r38f (hardware-recorded, filter scrub on relearn) 111.7–116.2k in all 7 runs over 4 boots, 0/28 per-repeat learning outliers; warm 1/1 ~61–62k.

## P0: robust hardware-recorded footprints (HWREC)

| id | kind | item | status |
|---|---|---|---|
| B-r36 | board | r36 = r34 + two-hit I append rule | rejected: 151.5/152.6/162.4k, table fills to 512 on every boot |
| B-r37b | board | r37b = silent multi-window I learning | done: I table 383/384/384 on all boots; 12/12 113.6–116.7k in 5 of 6 runs; one D-side outlier (136.6k, work phase) |
| S-r38 | sim+RTL | multi-window two-hit learning for the D slots (per-slot epochs) | gate hw12 6/6 PASS |
| B-r38 | board | route + 3 boots of r38; pass if all 12/12 runs ≤ ~121k with no work-phase outlier | done (r38c): 12/12 112.5–114.8k in all 6 runs, no work-phase outlier |
| S-noise | sim | directed test `hwrec_inoise`: one-off code blocks must not grow the I table | done: r36 PASS (65→65→131→133), r34 control FAIL (→329) |
| S-dvar | sim | D-side noise test (folded into S-r38) | superseded by S-r38 |
| S-iwrap | sim+RTL | I filter has the same 2-bit epoch wrap as the D filters | dropped: the code table is learned once per boot (one BPHW learn per session) and never relearned, so its epoch never wraps in use |
| C-swdel | code | delete software prctl/footprint learning paths (kernel, benchmark, RTL config path) now that HWREC is robust | next |
| B-r38f | board | r38f (D filter scrub on relearn): pass if 0 learning outliers across 3 sessions + 7-case repeat session | done: 0/28 in the repeat session, 1/100 overall (mild); 12/12 111.7–116.2k |
| A-tosw | board analysis | tosw phase looked bimodal (5.2k vs 10–12.5k) | done: sampling artifact of phase matching (cells with more matched rounds include slow rounds; base shows the same split); whole-round spread is 111.7–116.2k |

## Gap to warm: refill bandwidth (~840 lines/switch at ~30 cycles/line on the board)

| id | kind | item | status |
|---|---|---|---|
| S-lx | sim | Linux-proxy ping-pong: does bandwidth limit the gap? | ~450 lines: no (12 lanes 94.9%, 16 lanes 94.8%, wide 96.4%); ~706 lines: no either (12 lanes 99.3%, 16 lanes 99.8%, wide 100.6%) — done |
| S-pipe | sim+RTL | pipeline the UCE prefetch installer (overlap read_tag/check/invalidate of line N+1 with line N's fill) to cut cycles/line without the 512-bit datapath | dropped for now: S-lx shows no bandwidth gap at Linux size |
| S-half | sim+RTL | 2-beat (256-bit) install instead of 8×64 or 1×512: most of wide fill's gain at about half its area/timing cost | on hold (as S-pipe) |
| S-l16 | sim | 16 lanes without wide fill | done: 25.3 c/l (12 lanes 29.8; wide@12 24.5; both@16 20.3) |
| A-hier | fpga | per-module LUT breakdown of r34 (`tools/hier_util.sh`) to find area to recover for lanes or wider install; run only when bp1 is idle | after r36 route |
| S-useful | sim | fraction of replayed lines actually touched before eviction in the pp benchmark (over-replay = wasted bandwidth) | backlog |

## Remaining gap after r37b (board: wake-path misses before the first trigger; sdrain wait)

| id | kind | item | status |
|---|---|---|---|
| B-wdrain | board | data slot triggered at the partner's wake for lead time (mode 18) | done, no gain: mode 18 was dead code on HWREC kernels; k65–k67 lose ~60 lines between wake and work; k68 (wake + switch retrigger) ties sdrain (111.9k vs 112.7k): the refill cost moves into the waker's tosw. The drain gap is a board bandwidth limit |
| K-cdrain | kernel+board | drain only the code prefix at the switch and let the data replay finish under demand (sdrain's +6.8k sw-phase wait, ~2 misses) | backlog, after r38 |

## P1–P3 (from the agreed plan)

| id | kind | item | status |
|---|---|---|---|
| P1-slots | sim+kernel | slot assignment for >2 tasks (today parent = 0/2, child = 1/3 are fixed); sim: 3–4 contexts rotating through 4 D slots | backlog |
| P2-ctx | sim | multi-context CSR ctxtsw integration in an isolated worktree | backlog |
| P3-tlb | board | sparse-page TLB workload | backlog |

## Dropped (with reason)

- Full 512-bit wide fill on PYNQ-Z2: r35 failed placement and r35b missed timing (WNS −1.86 ns). Sim-only: 24.5 vs 29.8 cycles/line at 12 lanes.
- Wider dcache fill (128/512): the core hangs before the first instruction.
- I append without a filter (r34): fills the table with one-off lines; 155–161k.
