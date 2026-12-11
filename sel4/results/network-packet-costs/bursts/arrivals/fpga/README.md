# Trace-paced lwIP response latency on the FPGA

Protected RPC reduced the FPGA's 99th-percentile time from scheduled arrival to verified reply on every schedule in all three boots. In the third schedule both transports processed 87.5% of packets in groups of 16. The median latency benefit there was 4.0%, compared with 39.4% on the first schedule, where only 6.25% of packets went in full groups.

| Schedule | Median latency, IPC / protected (ms) | p99 latency, IPC / protected (ms) | Paired p99 reduction |
| --- | ---: | ---: | ---: |
| Jan 1 | 2.25 / 1.36 | 11.30 / 10.71 | 5.2% |
| Jan 2 | 2.74 / 2.21 | 7.67 / 6.45 | 15.9% |
| Jan 3 | 29.44 / 28.09 | 54.95 / 52.98 | 3.6% |

Times are medians across boots of each boot's packet percentiles. Reductions are medians of the three paired relative differences. The model's p99 predictions differed from measured p99 by at most 4.7% relative to the measurement across all eighteen boot/schedule/transport combinations. This comparison uses these short schedules only. The full five-second multi-destination results remain simulations. [Per-boot observations and predictions](results.csv) · [Board session and image hashes](board.log)

For each of the three [MAWI capture prefixes](../README.md), we selected the IPv4 UDP/443 destination with the most packets in the five-second sample and took its first 256 arrivals. This selects a busy destination and a contiguous interval without selecting by observed RPC performance. The only input retained here is the packet timing. All packets become synthetic 64-byte UDP echoes. The three schedules span about 186, 185 and 64 ms from first to last arrival.

The seL4 guest polls the BlackParrot cycle counter until the next packet is due, then immediately issues the largest ready batch among 1, 4 and 16. The original intervals are rounded to the nearest cycle at the calibrated 12.5 MHz clock. Each pass starts with an empty queue and an already-running lwIP service. The protected pass binds the service before the epoch starts. The caller generates each batch, performs the crossing, checks the echoes and records the completion cycle in memory. It verifies the route, payload, IP identifier sequence, checksums, processing count and server timestamps. Printing occurs after each pass. Each packet's latency runs from its scheduled arrival until its batch has been verified by the caller.

Each schedule runs in ordinary, protected, protected, ordinary order. Each boot contributes 512 observed packet latencies per schedule and transport. The reported percentiles use nearest rank and pool those two passes within a boot. The model uses the identical 256 offsets and the independent service-time measurements from the earlier burst guest. Both retain packets that finish after the final arrival. These measurements use a memory interface, omit NIC/driver and wire delay, and select a busy destination from a short sample. They exercise a real lwIP handler and real crossings on the FPGA.

Generate the timing header using `python3 schedule.py mawi-jan*.prefix`, or use [the retained cycle offsets](schedule.h). Start with the [width-sweep guest](../../README.md), apply [the pacing changes](guest.patch), and place schedule.h beside sel4_rpc_network_test.c as udp_paced_schedule.h. Build and package with the width-sweep settings. The patched server's ordinary request limit exceeds the maximum possible ordinary calls in the guest. After checking its final reply, the caller suspends and destroys the server. Run `python3 compare.py` to verify all guest verdicts, batch widths, eligibility at dispatch, and packet coverage, and reproduce the paired measurement table.
