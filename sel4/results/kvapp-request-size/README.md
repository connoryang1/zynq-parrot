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
