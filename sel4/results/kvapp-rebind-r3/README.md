# Renewal of a live B+tree service binding

On one r3 FPGA boot, a checked client completed the original 64 multi-get requests after eight warmups. At the first measured request and every N requests thereafter, the timed request unbound and rebound the same endpoint before its first lookup. The zero-renewal control retained its original binding. Each run checked the complete request stream against the direct checksum and verified the renewal count. Both sweep directions shared one batched-IPC measurement (392,835 cycles).

At N=8 the two directions straddled parity (0.993× and 1.001×). At N=16 checked RPC was 1.087–1.089× faster, and at N=4 it was 0.851–0.854× as fast. These are tested intervals within one boot. The endpoint, address spaces, worker and tree stayed live throughout, so this measures binding turnover with a warm service. Process replacement, register spilling and independent service working sets require separate controls.

Guest source 345adde65, NBF SHA-256 f968849e660b6ed274f3112e636d9a344577a6384d8845d0838a93dbf5e0af88, r3 bitstream 34d3f78ceca4c0c7354b09337a9034b04dbf7cafd34d4ac5662c260ca83c8032. The board runner exited zero. Recompute results.csv with scripts/sel4/summarize_kv_lease.py and the retained kv-lease.log.
