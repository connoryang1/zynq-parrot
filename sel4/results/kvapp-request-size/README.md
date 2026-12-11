# B+tree multi-get by request size

A checked RPC handles one key per protected call. The IPC server handles all keys in a request in one seL4 call and reply. The table gives ordinary batched IPC cycles divided by checked RPC cycles for the same requests. Each guest boot measured eight requests of each size after warmup. The median is across the three per-boot ratios.

| Keys per request | Median speedup | Range across boots |
| ---: | ---: | ---: |
| 1 | 2.00× | 1.95–2.25× |
| 2 | 1.41× | 1.38–1.69× |
| 3 | 0.94× | 0.94–1.21× |
| 4 | 1.15× | 1.08–1.18× |
| 5 | 1.47× | 1.47–1.48× |
| 6 | 0.99× | 0.91–1.07× |
| 7 | 1.17× | 1.17–1.18× |
| 8 | 1.14× | 1.14–1.18× |

For the complete mix, checked RPC achieved 1.194–1.201× across the three boots (ratio of summed cycles). Restricting the comparison to requests of one through four keys gave 1.200–1.323×. Those ordinary messages fit the four RISC-V seL4 message registers. At five keys the request and reply exceed the kernel fastpath length limit. The measured increase in the ratio at five keys is consistent with that change. This guest did not count actual fastpath entries by size. Sizes three and six each favored batched IPC on two of three boots. Each size always occupies the same position in the repeating eight-request sequence and backend order is fixed, so these small samples cannot establish a general crossover rule.

All three boots used guest NBF SHA-256 58714f49be4520626c55a4234ea1f5f184df27c509e3d6120924b2650f35e56d on the same r3 bitstream (34d3f78ceca4c0c7354b09337a9034b04dbf7cafd34d4ac5662c260ca83c8032) in a single board session. Each backend ran the same deterministic key stream and matched the direct checksum. All size reporting occurred after timing. Reproduce [per-boot results](by-size.csv) with `python3 summarize.py kv-size?.log`. The script verifies the eight bucket totals sum exactly to each guest's recorded total for all six backends.

## Register-sized ordinary IPC

An additional three-boot experiment compared two software batching strategies in the same binary. Whole-request IPC sends all keys together. Register-sized IPC sends at most four keys in each message. Both use the same client loop and server with the same data, badge check, lookup and reply validation. The 64 measured requests need 64 whole-request IPCs or 96 register-sized IPCs. Both strategies ran twice, ordered whole, register-sized, register-sized, whole. Checked scalar RPC ran later and issued 288 protected calls.

For requests of five through eight keys, splitting the request reduced total IPC cycles by 10.9–11.4%. In the full request mix it reduced IPC cycles by 8.2–8.5%. Against this faster software baseline, checked RPC achieved 1.085×, 1.095× and 1.101× on the three boots. On five through eight keys alone the ratios were 1.037–1.050×. For one through four keys the two ordinary strategies send identical messages, and their aggregate cycles differed by 0.2–2.7%. The length gate explains fastpath eligibility. The guest does not record whether each message took the fastpath.

Use the smaller **1.095×** median for the full mix when comparing with the fastest tested software batching strategy. The earlier **1.19×** describes a whole-request IPC baseline. The three new boots used identical NBF 01970877928629b075787d0f0fa4fab158f894cbaa9b74227ef10e494898d33c on the same r3 board. [Per-boot paired totals](chunks.csv) are reproduced by `python3 compare_chunks.py kv-chunk?.log`.

### Effect of the public call interface

On the same three guest boots, **generic protected RPC reached parity with four-key IPC** (IPC/RPC ratios 0.9905×, 0.9965× and 0.9951×). The 1.095× median gain used the checked word API. Both protected clients performed one lookup per call. The generic client passed request/reply objects through the general service interface, while the word client used the register-message API and its matching service adapter. These timings compare both complete paths, including their software wrappers and handlers. The experiment does not isolate the cost of any one wrapper instruction. The `generic_cycles` and `chunk4_over_generic` columns in [chunks.csv](chunks.csv) retain the paired measurements.

## How long the service binding must stay live

The same three guests timed renewal of a warm B+tree service binding at the start of a request. The client unbound and rebound the existing endpoint. Worker, address spaces and tree stayed live. Each interval was measured twice per boot, once in each sweep direction. For each run the numerator is the mean of its boot's two four-key IPC passes and the denominator is the complete checked-RPC request time, including renewals.

| Requests between renewals | Renewals in 64 measured requests | IPC/RPC range across six comparisons |
| ---: | ---: | ---: |
| No renewal | 0 | 1.114–1.132× |
| 64 | 1 | 1.077–1.091× |
| 32 | 2 | 1.047–1.068× |
| 16 | 4 | 1.001–1.008× |
| 8 | 8 | 0.915–0.927× |
| 4 | 16 | 0.784–0.792× |
| 1 | 64 | 0.424–0.428× |

Keeping the binding for 16 requests produced near parity in all six comparisons. At 32 requests checked RPC retained a 4.7–6.8% throughput advantage under serial execution, while at eight requests four-key IPC won throughout. These observations cover one warm service and the tested renewal intervals. The lease sweep invokes the checked lookup from its own request loop, so use its zero-renewal row as its control. The headline 1.095× result uses the original scalar callback loop.

[Boot 1](renewals-boot1.csv) · [Boot 2](renewals-boot2.csv) · [Boot 3](renewals-boot3.csv). Run `python3 scripts/sel4/summarize_kv_lease.py --four-key sel4/results/kvapp-request-size/kv-chunk1.log` from the repository root. The checker verifies the direct checksum, successful guest verdict, renewal counts and sweep order.
