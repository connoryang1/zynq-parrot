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

## Did the same packets finish sooner?

For each of the 256 scheduled arrivals, compare its two ordinary IPC response times with its two protected response times on the same boot. Count an arrival as consistently faster on one transport only when both observations beat both observations on the other. This preserves packet identity when batching changes which requests finish together.

| Schedule | Arrivals consistently faster with protected RPC, by boot | Arrivals consistently faster with ordinary IPC, by boot |
|---|---|---|
| Jan 1 | 248, 244, 250 | 4, 9, 4 |
| Jan 2 | 212, 216, 205 | 13, 21, 12 |
| Jan 3 | 172, 232, 120 | 60, 0, 0 |

On Jan 1 at least 95% of arrivals finished sooner with protected RPC on each boot. On Jan 3 the p99 improved on all boots, yet on boot 1 ordinary IPC consistently served 60 of 256 arrivals sooner. On boot 3 the two observed ranges overlapped for 136 arrivals. A lower p99 therefore does not establish a latency improvement for each client request. These are descriptive comparisons of repeated arrivals on one FPGA. Reproduce the [packet counts](paired-packets.csv) with `python3 compare.py --paired-packets`.

## Where did the packets save time?

For each packet, the interval from its scheduled arrival to its batch's dispatch measures waiting. The interval from dispatch to verified completion measures the time the packet spends in that batch. The sum is exactly the packet's observed response time. The guest dispatches the largest eligible batch immediately. Changes in batch width, caller processing, stack work and transport all affect these intervals.

| Replay schedule | Mean waiting time saved (ms) | Mean time in the batch saved (ms) | Share of mean response improvement from waiting |
|---|---:|---:|---:|
| 1 | 0.356 | 0.364 | 49% |
| 2 | 0.419 | 0.247 | 63% |
| 3 | 1.628 | 0.133 | 92% |

Each boot contributes 512 packets per transport and schedule. The table reports the median of three within-boot differences or shares. The third schedule accumulated the largest backlog. Most of the latency improvement there reached later packets through a shorter wait for service. The shares describe mean response time. Percentiles of waiting and batch duration need not add to a response-time percentile. Physical receive and transmit paths remain outside every interval.

Run `python3 compare.py --components` to regenerate the [per-boot component measurements](components.csv). The checker reconciles component totals with the arrival-to-reply measurements for each transport before producing the table.

## How sensitive is the p99 benefit to time outside the guest?

The third schedule had the smallest percentage improvement and the largest absolute improvement. Its queued requests had long response times on both transports. To put the p99 reductions in end-to-end units, consider adding the same constant delay after every verified reply, with subsequent arrivals and service unchanged.

| Arrival schedule | Measured p99 time saved | Measured reduction | With 1 ms added | With 5 ms added |
| --- | ---: | ---: | ---: | ---: |
| 1 | 0.584 ms | 5.17% | 4.75% | 3.58% |
| 2 | 1.223 ms | 15.95% | 14.11% | 9.65% |
| 3 | 1.968 ms | 3.58% | 3.52% | 3.28% |

For a boot with IPC and protected p99 times of I and H, a constant D shifts both percentiles by D, so the reduction is (I − H)/(I + D). Each cell is the median of within-boot calculations. The last two columns use hypothetical delays. A driver that changes batching, arrival times or the service rate can also change the absolute difference. The [ARM Linux wire control](../../../wire-control/README.md) exercised a different network stack. Reproduce the [values](delay.csv) with [delay.py](delay.py) after regenerating results.csv from the FPGA transcripts.
