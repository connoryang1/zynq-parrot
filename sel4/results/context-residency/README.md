# Cost of sharing a register bank

The R3 FPGA core issues instructions from one hardware context at a time. Its two resident register banks allow two workers to take turns while retaining their architectural state. Contexts 0 and 1 occupy distinct banks after reset. A switch to a nonresident context replaces the current context in its bank, so alternating contexts 0 and 2 makes them share one bank. Both cases use the same physical core. The route uses BlackParrot revision `e232bc1cf5ea81661b3e1d7252ff2d7e9f624e86`. See the reset mapping and miss handling in `bp_be/src/v/bp_be_top.sv`.

The [existing handoff benchmark](../../../testing/mt_ctxtsw_nonresident_overhead_benchmark.c) warms each path, times 256 handoffs in an unrolled loop with the core-wide counter, and checks that both intended peers ran. It prints cycles per handoff multiplied by 100, in hexadecimal.

The [two-worker benchmark](streams.c) gives each worker 2,048 timed integer updates after 128 warmup updates. One update advances a 64-bit xorshift sequence. Both arrangements use the same instructions, initial values, peer stack and number of handoffs. Each worker does 1, 8 or 64 updates before handing off. Each trial checks both final computation results, the peer ID and return to context 0. Each guest runs the two arrangements in resident/shared/shared/resident order at each interval. The benchmark times the loop, including both computations and switches. Initialization, result checks and serial output occur outside the interval.

These are ordinary, cooperative bare-metal handoffs. The experiment isolates the cost of displacing register state. The OS scheduling frequency, useful work between switches and use of the service determine the application-level cost of reserving a context.

## Can the same guest measure a protected call with one register bank?

The deployed R3 RTL requires the service to be resident in a physical bank different from the active caller during descriptor preparation. The call checks that the service context is resident, and return checks that the caller is resident. Changing the peer from context 1 to context 2 in the cooperative benchmark therefore does not create a matching one-bank protected call. The relevant conditions appear in [descriptor preparation and protected call/return readiness](https://github.com/connoryang1/black-parrot/blob/e232bc1cf5ea81661b3e1d7252ff2d7e9f624e86/bp_be/src/v/bp_be_top.sv#L657-L735).

A whole-bank comparison would require a second implementation that preserves both architectural contexts while time-sharing the active register file. Both implementations would need identical call authorization, private register contents, return semantics and service code. The current FPGA measurements answer narrower questions. [Keeping two cursor fields live](../stateful-cursor-fpga/equal-resume/README.md) saved two cycles at the median. [Timing the existing seL4 integer-frame accesses](../kvapp-register-liveness/kernel-fastpath/timing/README.md) measured 112.1 cycles across four windows per request. Neither number can be subtracted from the protected round-trip saving to estimate the effect of the whole bank.

## Reproduction

Set `ZP_INSTALL_DIR` to the BlackParrot cross-tool installation and `NBF_TOOL` to the matching `bp_common/software/py/nbf.py`. Run [build.sh](build.sh) with an output directory. Launch three replicas of each guest with [the locked FPGA runner](../../../scripts/sel4/board_run_sel4.sh) and R3 bitstream SHA-256 `34d3f78ceca4c0c7354b09337a9034b04dbf7cafd34d4ac5662c260ca83c8032`. The NBF hashes for the ring and stream guests are `8210fa5a30396e02a02e2f5f580bf846416ea384d32c6ce1e713c7535004f155` and `b9792a21e054db5ddfd55e7706796e38b53bc8ddfb416f5fdf9945705eb5df45`. Run `python3 summarize.py DIR` with the three stream transcripts named `stream1.log` through `stream3.log` (optionally gzipped). It averages the two repetitions within each guest run and takes the median of the three paired percentage differences.

## Results

Across three guest runs on the same loaded overlay, the ring recorded 6.09 cycles per resident handoff and 10.12 when the workers shared a bank. The guest calculated the difference from the raw totals before truncating to hundredths, giving 4.02 extra cycles per handoff. The protected call instruction and seL4 were outside this measurement. [Board record](ring-board.log)

| Integer updates per worker before each handoff | Cycles with separate banks | Cycles with a shared bank | Extra elapsed time |
|---:|---:|---:|---:|
| 1 | 94,238.5 | 114,705 | 21.72% |
| 8 | 43,529.5 | 45,831 | 5.29% |
| 64 | 34,119 | 34,407 | 0.84% |

The paired percentages agreed to the reported precision across three guest runs. The table includes the same 4,096 timed updates in each row. The duration of the interval between handoffs determines how much extra wall time the workers incur by sharing one bank. [Board record](stream-board.log)
