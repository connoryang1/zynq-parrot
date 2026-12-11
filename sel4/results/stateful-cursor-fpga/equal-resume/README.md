# Isolating cursor storage with the same hardware resume path

Keeping the leaf pointer and slot in registers saved **two cycles on the median complete lookup**, from 538 to 536 cycles (0.37% fewer cycles). All three FPGA boots reproduced those medians in both orders. In contrast, the earlier 509-to-501 comparison changed both storage and entry semantics. Both new arms resume immediately after the same protected return instruction.

| Median interval, cycles | Cursor in memory | Cursor in registers |
| --- | ---: | ---: |
| Call start to handler timer | 306 | 306 |
| Handler on keys within a leaf | 34 | 32 |
| Handler on the last key of a leaf | 44 | 39 |
| Handler timer to completed return | 198 | 198 |

Each boot scans 17 eight-key leaves four times in memory/register/register/memory order. The caller verifies all 136 keys in each scan and two end-of-scan replies. Statistics use the 135 keys after the first key and before end of scan. On the last key of each leaf the cursor also updates its leaf pointer. The memory handler loads the leaf and position and stores the updated position. The register handler carries the leaf in t1 and the position in a7. Both use hardware register banks for the rest of the call. [Disassembly](entries.disasm) · [Per-slot timings](summary.csv)

The first memory slot incurred additional cycles outside the median. Summed over the 135 recurring keys, registers saved about 3.0% versus the first memory slot and 0.42% versus the last. The two-cycle median avoids attributing that order effect to cursor storage. This bare-metal benchmark uses two translation roots mapping the benchmark image. It measures storage for these two live fields, without worker scheduling, setup or a whole-bank replacement. The seL4 application results measure different operations.

Apply guest.patch to revision 9e4b9f717, build with testing/rpc_cursor/build.sh and analyze store1.log through store3.log using testing/rpc_cursor/storage.py. The FPGA bitstream SHA-256 starts with 15bdef20 and the guest SHA-256 with 5f1984f9. [Board identities and run status](board.log) · [Guest source changes](guest.patch)
