# How many B+tree requests pay for renewing a binding?

Renewing the hardware binding to the same running worker every **eight requests** made protected RPC slower than ordinary seL4 IPC in all six comparisons. At **ten requests**, protected RPC was just ahead in all six, by 0.1–1.1% in throughput. At **sixteen**, its median advantage was 8.7%. Both transports completed each multi-key request in one round trip. The client and worker already existed when timing began.

| Renew every N requests | Renewals charged in 64 timed requests | Median IPC/protected cycles | Range |
| ---: | ---: | ---: | ---: |
| Never | 0 | 1.294× | 1.287–1.309 |
| 64 | 1 | 1.213× | 1.205–1.223 |
| 32 | 2 | 1.164× | 1.157–1.173 |
| 22 | 3 | 1.126× | 1.116–1.143 |
| 16 | 4 | 1.087× | 1.081–1.099 |
| 13 | 5 | 1.069× | 1.062–1.075 |
| 11 | 6 | 1.033× | 1.030–1.040 |
| 10 | 7 | 1.004× | 1.001–1.011 |
| 8 | 8 | 0.977× | 0.974–0.994 |
| 4 | 16 | 0.800× | 0.797–0.803 |
| 1 | 64 | 0.389× | 0.389–0.391 |

Every renewal includes removing and reinstalling the binding, starting at the first timed request. A final partial interval counts. For example, renewing every ten requests charges seven renewals over 64 requests. Three boots of one guest image ran the sweep in both directions. Ordinary IPC used the faster of two paired choices per boot: all requests through the shared page, or registers for up to four keys and the page for larger requests. The protected client always used the page. Each pass verified the checksum and all 288 measured lookups after eight warmup requests.

The [previous sweep](../../renewal/README.md) used copied protected messages and needed two calls for some requests. The new sweep measures the cost of renewing a binding when both paths batch equally. It keeps the same server address space, endpoint and already-mapped page. Selecting a different service or creating a new process may have a different cost.

Apply [the guest change](renewal.patch) on top of the [matched-page experiment](../README.md). Reproduce the [66 comparisons](comparison.csv) with `python3 summarize.py renew-page?.log` from this directory. [Board session and image hashes](board.log) · [First boot](renew-page1.log) · [Second boot](renew-page2.log) · [Third boot](renew-page3.log)
