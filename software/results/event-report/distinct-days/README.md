# Eight daily earthquake reports on the FPGA

Protected RPC used **2.88% fewer cycles** than ordinary seL4 IPC over a complete parser worker lifetime. Two events per call was the fastest tested batch size for each transport on every boot. The worker parsed 64 distinct GeoJSON events for each of eight days, using the same worker for all 512 events. The earlier eight-report test repeated the first day's records and saved 3.04% of cycles at the same batch size.

| Guest boot | Ordinary IPC cycles | Protected RPC cycles | Cycles saved |
| ---: | ---: | ---: | ---: |
| 1 | 22,352,000 | 21,732,495 | 2.77% |
| 2 | 22,371,047 | 21,722,240 | 2.90% |
| 3 | 22,362,265 | 21,719,617 | 2.87% |
| 4 | 22,356,588 | 21,711,464 | 2.89% |
| 5 | 22,380,683 | 21,718,172 | 2.96% |
| 6 | 22,341,398 | 21,725,926 | 2.75% |

Six guest boots rotated direct calls, ordinary IPC and protected RPC at one and two records per call. Across all 36 runs, the caller checked the returned timestamp and significance for 18,432 events and the hourly maxima for all 288 reports against the independent Python oracle. Timing includes worker setup, processing and teardown. All data began in memory on one FPGA board, and the six guest boots ran in two groups of three. The input image changed between this experiment and the repeated-day experiment, so their difference cannot be attributed to caching alone.

[Data and workload](../../../applications/event_report/README.md) · [Repeated-day comparison](../eight-reports/README.md) · [All measured cycles](fpga.csv) · [Summary by batch size](summary.txt) · [Guest identities](images.json) · [Board session](session.txt)

Reproduce the summary with `python3 software/applications/event_report/check_fpga.py --reports 8 software/results/event-report/distinct-days/day?.log.gz` from the repository root.

[Startup and teardown measurements](stages/README.md) separate process configuration, call-path setup and cleanup in a six-boot follow-up.

A [two-report measurement](two-reports/README.md) tests how soon the worker recovers its setup cost.
