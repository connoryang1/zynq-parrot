# Are sixteen UDP packets available for a single destination?

The FPGA width sweep supplied all packets immediately. We checked a different question using timestamps from a public transit-link capture. If a packet reaches an empty queue, how often do fifteen more packets for the same destination IP and UDP port cross the observation point within a given time? We counted each eligible packet as a possible first arrival. Candidates overlap. These fractions describe opportunities to fill a batch from new arrivals, rather than the batch sizes an actual scheduler would choose.

| Destination UDP port | Eligible starting packets | Within 10 µs | Within 100 µs | Within 1 ms |
| --- | ---: | ---: | ---: | ---: |
| 53 | 61,646 | 0 | 0 | 6 |
| 443 | 44,595 | 0 | 112 | 2,348 |

Across the three samples, 0.25% of port-443 candidates had fifteen followers within 100 µs, rising to 5.27% within 1 ms. The latter fraction varied from 1.47% to 8.49% by day. Port numbers identify the traffic class. We did not inspect application payloads. The [per-capture counts](counts.csv) include each numerator and denominator.

We took the first five seconds of the 14:00 MAWI samplepoint-F trace on each of January 1, 2 and 3, 2024. We chose three consecutive calendar dates and the same fixed prefix of each recording before counting. The first 32 MiB of each gzip stream covered the interval. We included IPv4 UDP datagrams with a visible UDP header and excluded possible starting packets in the final millisecond to give each candidate the full observation window. Endpoints are grouped by anonymized destination address and port. No addresses or packets are redistributed. [January 1](https://mawi.wide.ad.jp/mawi/samplepoint-F/2024/202401011400.html) · [January 2](https://mawi.wide.ad.jp/mawi/samplepoint-F/2024/202401021400.html) · [January 3](https://mawi.wide.ad.jp/mawi/samplepoint-F/2024/202401031400.html)

The observation point sees only traffic crossing that link. Other paths, NIC queues, a busy CPU, polling intervals and a worker serving multiple destinations can all change the batch available to a real service. The sample covers 15 seconds of holiday-period traffic. Neither the counts nor the selected wait windows establish production latency, a packet-size distribution for the echo benchmark, or an FPGA speedup.

To reproduce, download bytes 0–33554431 inclusive of each linked gzip capture, naming the files mawi-jan01.prefix through mawi-jan03.prefix. Check the [prefix hashes](prefixes.sha256) and run `python3 arrivals.py mawi-jan*.prefix`. A separate decode using tcpdump's IPv4 destination-port filter reproduced all eighteen numerator/denominator pairs.

## Batching while the worker is busy

An arrival can have few immediate followers and still join a batch if the worker is busy with earlier arrivals. We replayed each destination queue independently, starting empty and dispatching as soon as the worker was free. At dispatch the worker took the largest measured width it could fill (16, 4 or 1). The following entries are the percentage of packets served in full batches of 16. Each cell gives ordinary IPC followed by protected RPC.

| Destination port | Jan 1 | Jan 2 | Jan 3 |
| --- | ---: | ---: | ---: |
| 53 | 43.1% / 43.0% | 0.1% / 0.1% | 0.1% / 0.1% |
| 443 | 7.7% / 7.4% | 66.0% / 62.4% | 68.2% / 64.6% |

Busy time per call came from the [three-boot width sweep](../README.md). For each transport and width we used the mean of all timestamped calls on each boot, then converted the median of the three means using 80 ns per cycle. For widths 1, 4 and 16, this gave 0.643, 1.968 and 7.403 ms for ordinary IPC and 0.532, 1.858 and 7.144 ms for protected RPC. Both workers were assumed already available and the protected binding stayed live. Each queue drained after arrivals stopped. On Jan 2, 5,703 of 23,258 port-443 packets on the ordinary path started service after the five-second capture window. Long queues can yield wide batches while imposing substantial delay.

This is a queue simulation driven by observed arrivals and by measured costs for synthetic 64-byte echoes. Packets keep their observed timestamps and destination group but all use the same echo workload. The model gives each destination a dedicated worker and excludes NIC, driver, competition between destinations, drops, queue limits and initial backlog. It measures the sensitivity of batch formation to service time at the FPGA's clock. A faster worker, a different payload or an actual server deployment may behave differently. Run `python3 queued.py mawi-jan*.prefix` to reproduce the [call counts and drain statistics](queued.csv).

## Arrival-to-return latency

For every observed arrival we measured simulated time until its synchronous batch returned to the caller. The following table gives the 50th and 99th percentiles in milliseconds when each dispatcher can use widths 1, 4 and 16. Each percentile weights packets equally across the destination queues for that port and capture. Every packet contributes, including those served after the capture window. An individual packet's latency includes queueing and its whole batch's service time.

| Sample | Port | Ordinary IPC median | Protected median | Ordinary IPC p99 | Protected p99 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Jan 1 | 53 | 1.86 | 1.12 | 363.35 | 184.71 |
| Jan 2 | 53 | 0.64 | 0.53 | 4.32 | 3.69 |
| Jan 3 | 53 | 0.64 | 0.53 | 4.22 | 3.61 |
| Jan 1 | 443 | 0.64 | 0.53 | 32.79 | 31.15 |
| Jan 2 | 443 | 18.85 | 14.93 | 2,633.87 | 2,487.48 |
| Jan 3 | 443 | 114.13 | 75.88 | 1,200.64 | 1,085.75 |

On Jan 2 port 443, allowing immediate batching reduced ordinary IPC's simulated p99 from 5.10 s to 2.63 s. Changing to protected RPC with the same batching policy reduced p99 further to 2.49 s. The multi-second tails reflect sustained queueing at the modeled FPGA service rate. The model assigns each width a constant measured mean service time, so the latency distribution reflects arrival timing, destination load and batch composition. It omits variability between calls of the same width. The endpoint is the modeled caller's return, before any physical packet transmission. Run `python3 latency.py mawi-jan*.prefix` for the [full results with and without batching](latency.csv).
