# How often can the B+tree service renew its binding?

The protected service finished ahead of explicit-register seL4 IPC when it renewed its binding every eight requests. Ordinary IPC won when the service renewed every four. All three guest boots gave the same ordering in both directions of the sweep.

| Requests between renewals | Median IPC cycles / protected cycles | Range across six passes |
| --- | ---: | ---: |
| No renewals | 1.368× | 1.362–1.381 |
| 64 | 1.298× | 1.295–1.310 |
| 32 | 1.255× | 1.252–1.272 |
| 16 | 1.181× | 1.176–1.187 |
| 8 | 1.064× | 1.061–1.066 |
| 4 | 0.883× | 0.879–0.889 |
| 1 | 0.444× | 0.442–0.445 |

Each pass handles 64 timed text requests for 288 B+tree lookups, with up to four keys per transfer. The client unbinds and rebinds the same live worker inside the timed request, beginning with the first measured request. The zero-renewal pass uses the same counting wrapper. Worker creation, tree construction and eight warmup requests precede timing. Requests five through seven between renewals were not tested. The experiment measures the cost of renewing authorization for a warm service. Switching among different workers or clients could change that cost.

The numerator is the mean of the two same-boot explicit-register IPC passes. The denominator is one complete protected sweep pass. Each guest runs the intervals in forward and reverse order after the ordered IPC/RPC/RPC/IPC comparison. The six sweep observations cover three boots of one binary on one board. Every guest checked its output checksum, lookup count and number of renewals and passed the complete test suite. [Per-pass cycles](comparison.csv) · [Board session and image hashes](board.log)

Apply the [renewal change](renewal.patch) on top of the [explicit-register guest](../README.md). Run the repository's scripts/sel4/summarize_kv_lease.py with --copied and one transcript to reproduce its renewal rows. The three source transcripts are [boot 1](renew1.log), [boot 2](renew2.log) and [boot 3](renew3.log).
