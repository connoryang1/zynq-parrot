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
