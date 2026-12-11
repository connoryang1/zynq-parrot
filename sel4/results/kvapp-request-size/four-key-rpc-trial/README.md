# Four keys per checked protected call — rejected FPGA measurement

This trial matched the four-key ordinary IPC batching policy with a dedicated protected multi-get entry. Each message carried up to four keys and returned the corresponding values through the existing checked-word API. Both used the same tree lookup and direct checksum oracle. No RTL changed. The [guest delta](guest.patch) applies to revision 53d7a40e3 and is separate from the passing benchmark.

On the first r3 FPGA boot the direct control, scalar checked client and both four-key ordinary IPC passes matched the expected checksum. The four-key checked client reported 45 failed application requests across the 72 measured and warmup requests together. Its stream checksum differed from the direct control and the guest declared failure. The batch callback can report a failure for an incomplete disposition, non-OK status or unexpected reply length. The transcript does not distinguish them. No speedup can be calculated from that arm. The prior 1.095× result still describes scalar checked RPC against four-key IPC. A matched four-key comparison remains open.

[Guest transcript](guest.log). Guest NBF SHA-256 was 2dda864e47e009b529908adeff1fd68bed38b7f57ba896fc3c34a7a905c1333b. The r3 bitstream SHA-256 was 34d3f78ceca4c0c7354b09337a9034b04dbf7cafd34d4ac5662c260ca83c8032.
