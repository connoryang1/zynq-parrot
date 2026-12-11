# Cost of repeating warm register-frame traffic during ordinary IPC

Repeating 29 register stores and 29 loads on each leg of the IPC round trip made all 12 matched application passes slower on the FPGA. The median paired increase was **171 cycles per request (3.68%)**. Individual pairs ranged from 102 to 209 extra cycles (2.19–4.52%).

| Guest boot | Median extra cycles per round trip, four pairs | Median increase in request cycles |
| --- | ---: | ---: |
| 1 | 151 | 3.25% |
| 2 | 150 | 3.23% |
| 3 | 174 | 3.75% |

The diagnostic runs the fastest ordinary B+tree client, which uses registers for small requests and a shared page for larger ones. Both modes execute the standard register saves and restores. The repeat mode writes 29 of the outgoing register slots again immediately after the usual save, then reads 29 incoming register slots immediately before the usual fastpath restore. A successful Call and ReplyRecv pair thus executes 116 additional eight-byte frame accesses. The linked [instruction blocks](conditional-blocks.disasm) identify every repeated slot. The two omitted outgoing slots are the return address and t0, which already contain kernel temporaries. Both modes read the same mode flag and execute the same conditional branches with opposite outcomes.

Each guest runs the same deterministic 64 measured requests per pass after eight warmups. Eight passes give four adjacent comparisons, with normal first in two pairs and repeat first in two. All eight diagnostic passes use ordinary IPC while the same server is live. The protected transport runs separately as an output control. Timings include the full multi-get workload. The mode remains set throughout each pass, so interrupts during the repeat mode can also incur the extra entry stores.

Repeating the stores just after a save and adding loads before an ordinary restore expose the cost of additional accesses to warm frames. The initial stores can miss, and the extra loads can warm the normal restore. Instruction fetch and branch direction also change between the measured paths. Removing the original saves and restores while preserving the isolation contract is a different experiment. The separate [fastpath counter guest](../counters/README.md) verified that the ordinary hybrid IPC baseline used the fastpath in both directions.

All three boots passed the full suite and all output and size-bucket checks. Apply the [guest changes](guest.patch) to the [matched-page guest](../../../kvapp-request-size/four-key-copied/register-ipc/shared-page/matched) and the [kernel changes](kernel.patch) to its materialized kernel. Run `python3 summarize.py frame?.log` to reproduce the [paired results](pairs.csv). [Board and guest identities](board.log) · [Boot 1](frame1.log) · [Boot 2](frame2.log) · [Boot 3](frame3.log)
