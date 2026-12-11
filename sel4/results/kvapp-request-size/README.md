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
