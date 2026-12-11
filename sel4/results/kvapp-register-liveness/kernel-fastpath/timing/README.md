# Timing the original seL4 register-frame instructions

In the fastest ordinary B+tree IPC configuration, the measured register-save and restore blocks took **112.1 cycles per complete request** at the median (112.0–112.3 over six passes). This is the sum over kernel entry and exit for both the client Call and the server ReplyRecv. The measurement covers 108 of the 120 integer frame accesses in that round trip.

| Timed instructions per round trip | Median cycles per request |
| --- | ---: |
| 58 original stores, 29 on each entry | 60.1 |
| 50 original loads, 25 on each fastpath exit | 52.0 |
| Four windows combined | 112.1 |

Three boots ran the faster register-or-page IPC workload twice each. Each pass contained 64 requests with 64 successful Call and 64 successful ReplyRecv fastpaths. Both protected comparison passes in every boot recorded zero fastpath entries and zero frame-window cycles. All application outputs and guest verdicts passed. The six samples are pass averages on one FPGA.

The kernel reads the global cycle counter immediately before and after each contiguous instruction block. The entry timer starts after the return-address store and ends before saving the interrupted t0. On exit the timer ends before loading t5, t6, t1 and t0. The linked kernel still executes all original frame accesses and preserves the architectural state. A pair of adjacent counter reads in the diagnostic syscall returned one cycle in every measured pass. The table reports raw intervals, including the counter-read cost, without subtraction. The timers observe issued frame operations under this pipeline and cache configuration. They do not count delayed cache writeback or establish the effect of removing the register bank.

For scale, the [uninstrumented application](../../../kvapp-request-size/four-key-copied/register-ipc/shared-page/matched/README.md) saved a median 1,037 cycles per complete request. That is a separate guest image. Comparing these numbers cannot apportion the application speedup between banking, kernel control flow and other changes in the memory system.

Start with the [fastpath counter guest and kernel](../counters/README.md) and apply [the timing change](timing.patch) to its materialized kernel. It is specific to the single-core RV64 FPGA diagnostic. Run `python3 summarize.py timereg?.log` for the [per-pass cycles](frame-cycles.csv). Run the parent directory’s inspect_frames.py with --timed, the kernel ELF and the NBF to verify the full frame slots, timer windows and linked instruction bytes in the guest image. [Binary verification](binary.txt) · [Board and guest identities](board.log) · [Boot 1](timereg1.log) · [Boot 2](timereg2.log) · [Boot 3](timereg3.log)
