# Register traffic on a successful seL4 IPC fastpath

In the linked RV64 kernel used for the matched B+tree experiment, the common trap entry saves all 31 writable integer registers to the outgoing thread's frame. Both successful fastpath exits load 29 integer registers from the incoming thread's frame. The kernel supplies the badge and message information in the other two registers (a0 and a1). The count excludes control registers, message copying and other kernel work. The [checker](inspect_frames.py) locates each complete disassembled function uniquely in the exact NBF identified in the [accepted board session](../../kvapp-request-size/four-key-copied/register-ipc/shared-page/matched/board.log) and verifies each register slot. [Verified counts and addresses](verified.txt)

| Successful ordinary IPC path | Integer-register stores | Integer-register loads | Bytes addressed by those instructions |
| --- | ---: | ---: | ---: |
| One Call fastpath | 31 | 29 | 480 |
| One ReplyRecv fastpath | 31 | 29 | 480 |
| One steady-state round trip using both | 62 | 58 | 960 |

The 960 bytes count architecturally addressed data, including repeated accesses to the two thread frames. Cache hits can serve these accesses. The application transcripts establish correct output and elapsed cycles; they contain no counters for fastpath hits or traffic to DRAM. The table describes a pair of successful fastpaths. [Two later FPGA counter boots](counters/README.md) confirmed every measured Call and ReplyRecv took these fastpaths in the fastest ordinary IPC comparison.

For an eligible resident protected call, the r3 RTL selects the service's integer-register bank and installs nine register positions: four payload slots, the stack, global and thread pointers, the caller badge and message metadata. A protected return selects the caller's bank and installs six positions for payload and outcome. Unused payload slots receive zero. The caller's other integer registers stay in its bank; the hardware holds its return PC separately. A single masked bank write can update several positions together. The two masks describe datapath behavior, not a count of software stores. [r3 install masks](https://github.com/connoryang1/black-parrot/blob/e232bc1cf5ea81661b3e1d7252ff2d7e9f624e86/bp_be/src/v/bp_be_top.sv#L772-L816) · [Bank write enables](https://github.com/connoryang1/black-parrot/blob/e232bc1cf5ea81661b3e1d7252ff2d7e9f624e86/bp_be/src/v/bp_be_regfile_mt.sv#L182-L216)

The measured 1.290× application speedup includes descriptor checks, address-space switching, software wrappers and avoiding the kernel handoff. This inspection identifies a concrete difference in how the two paths preserve integer state. A cycle estimate for the register banks alone still needs a comparison that keeps the protected transfer and its isolation contract fixed while changing how register state is preserved. [Matched FPGA timings](../../kvapp-request-size/four-key-copied/register-ipc/shared-page/matched) · [Existing caller-spill experiment](../README.md)

A [three-boot timing experiment](timing/README.md) brackets 108 of the original 120 frame accesses and measures 112.1 cycles per round trip at the median.
