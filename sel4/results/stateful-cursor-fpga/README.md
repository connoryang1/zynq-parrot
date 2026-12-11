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
