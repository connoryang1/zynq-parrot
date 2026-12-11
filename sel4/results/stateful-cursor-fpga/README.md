# Resuming a live B+tree leaf cursor on the FPGA

A physical BlackParrot boot returned one key at a time from a 136-key range scan, followed by two end-of-scan replies. The fixed-entry service keeps its leaf pointer and position in memory. The resumed service retains both in registers. The two paths share the cursor-step implementation and check every returned key. The bare-metal guest uses distinct translation roots mapping the shared benchmark image. The timings cover the protected request, service and reply. They exclude binding and OS scheduling.

| Slot and mode | Recurring valid keys | Median cycles per key | Total cycles for those keys |
| --- | ---: | ---: | ---: |
| 1, fixed | 135 | 509 | 70,881 |
| 2, resumed | 135 | 501 | 67,770 |
| 3, resumed | 135 | 501 | 67,770 |
| 4, fixed | 135 | 509 | 68,868 |

The first key in each slot bootstraps the service. It and the two end-of-scan calls are reported separately in the [checker output](boot1-summary.txt). Resuming saved eight cycles on the median recurring key in either comparison. Ratios of summed recurring-key cycles were 1.046× for the first pair and 1.016× for the reverse pair. The fixed pass at the beginning incurred more cycles than the fixed pass at the end. These four slots are one boot. This measures a cursor carried across calls in a mechanism benchmark; the seL4 multi-get application uses a separately measured fixed-entry server.

Run the [checker](../../../testing/rpc_cursor/analyze.py) on the [full transcript](boot1.log). Build inputs, ELF/NBF hashes and the bitstream identity are in the [target description](../../../testing/rpc_cursor/README.md).

Two more guest boots reproduced the same median in every slot: 509 cycles for fixed entry and 501 for resumed entry. The median service interval was 40 versus 32 cycles; the median intervals before and after the service were unchanged (271 and 198 cycles). Across all three boots the reverse-order pair saved 1.6% of recurring-key cycles. The first pair saved 4.4%, because the first fixed run also spent more time before reaching the service. The eight-cycle median reduction is the repeatable service-local effect. [Boot 2](boot2.log) · [Boot 3](boot3.log)

A subsequent experiment holds the resume mechanism constant on both paths. It attributes two median round-trip cycles to register storage of the cursor fields on this build. [Same-resume comparison](equal-resume/README.md)
