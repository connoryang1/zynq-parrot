# One IPC call per multi-get request

Ordinary seL4 IPC took 393,992 cycles to process 64 text requests with one call per request, compared with 793,034 cycles with one call per key. The checked protected API took 330,739 cycles with one call per key, a 1.191× speedup over batched IPC. The specialized path took 228,485 cycles (1.724×), and generic protected RPC took 369,039 cycles (1.068×). All paths produced the same checksum. Timings cover 288 lookups after 36 warm-up lookups and exclude binding and worker setup.

These first-run totals use fixed path order. The r3 FPGA ran the guest built from 38e9d39eb with ASID reuse, UP-local fences, the 4 MiB pool and the thread-resume test disabled for this bitstream. Guest NBF SHA-256 is fe3ad6c04dc86228539f4015caaf19e015886a138233824ec46a1d7e0f69dd71. The guest, core and board runner passed. Recompute the paired ratios with python3 scripts/sel4/summarize_kv_batch.py sel4/results/kvapp-batched-r3/batch-r3.log.

Two more boots of the same guest passed all output and completion checks. Across the three boots the speedups over batched IPC were 1.190–1.195× for checked RPC, 1.068–1.074× for generic RPC and 1.724–1.736× for specialized RPC. Each boot used the same path order. The two repeats shared a board reservation and overlay load.
