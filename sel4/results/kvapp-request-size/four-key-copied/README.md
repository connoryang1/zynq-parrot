# Four keys per call with the public copied-message API

The fastest tested ordinary IPC baseline uses seL4’s explicit message-register interface. Across three order-controlled boots the protected service achieved **1.379×** against that implementation. The conventional IPC-buffer baseline below gave 1.402×. [Explicit-register comparison](register-ipc/README.md)

Both the ordinary seL4 IPC client and the protected client send at most four keys and receive one value per key. They issue 96 transfers for the same 64 timed text requests (288 lookups). Eight warmup requests bring the complete oracle to 324 lookups per pass. The client parses the text requests, formats each response and validates the stream digest. The process, tree and binding are live during the measured interval.

The protected client uses the generic public API with forced hardware routing. It checks the returned path, status and reply length before using the values. Its server runs the same dedicated batch handler as the earlier unsuccessful checked-word trial. Reproduce the first guest by applying [the original batch service](../four-key-rpc-trial/guest.patch) to revision 53d7a40e3 and then [the copied-message client](../four-key-rpc-trial/copied-client.patch). The hardware is the r3 bitstream 34d3f78ceca4c0c7354b09337a9034b04dbf7cafd34d4ac5662c260ca83c8032.

On the [first boot](first-boot.log), both ordinary IPC passes completed in 358,695 and 358,531 cycles. Protected RPC used 253,995 cycles, giving 1.412× against the mean of the two IPC passes. The direct, ordinary IPC and protected results agreed on the complete checksum. This guest ran the two IPC passes before the protected phase. Its NBF SHA-256 was f7ad9ea45b635ed32f76bd885eaa4275a881e6de5cd111cd257ed785f94ccc4b.

The [order change](order.patch) additionally runs two protected passes between the two four-key ordinary IPC passes. Use the [checker](compare_copied.py) on each full board-runner log to validate the totals and ordering. Paired ratios compare the two adjacent passes on either side, and the combined ratio weights all timed requests equally.

## Repeated comparison with reversed execution order

Three guest boots ran on one PYNQ-Z2 in the same board reservation using the same NBF (SHA-256 35161f17d9e71d7d244e589b743983ac21210938c2b6bd7d9f33c848c267a865). All three passed. Each pass measured the same 64 text requests with four keys per transfer on both paths. The IPC/RPC/RPC/IPC order gives two adjacent comparisons with opposite orders in each boot.

| Boot | IPC first | RPC first | RPC second | IPC last | Combined IPC/RPC |
| --- | ---: | ---: | ---: | ---: | ---: |
| [1](copy-order1.log) | 364,816 | 256,176 | 258,465 | 356,776 | 1.402× |
| [2](copy-order2.log) | 361,741 | 254,663 | 255,357 | 363,004 | 1.421× |
| [3](copy-order3.log) | 364,788 | 256,220 | 258,404 | 356,760 | 1.402× |

The four timing columns give total cycles per pass. The per-boot median speedup was **1.402×**, or 28.7% fewer cycles for the measured requests. Both within-boot comparisons favored the protected path on every boot (1.380–1.424× across the six pairs). These results cover a single live service, one deterministic request stream and a warm tree. Run `python3 compare_copied.py copy-order?.log` in this directory to reproduce each ratio.

## How much can a handoff save without a tree lookup?

The same three guest boots also sent one word (41) to a service that added one and returned 42. Each route ran through the generic RPC interface, checked the answer and measured 64 calls after warmup. The software route used ordinary seL4 IPC. Its per-boot median round trips cost 1,797, 1,796 and 1,797 cycles. The hardware route took 564 cycles on each boot. That gives a 3.18–3.19× round-trip speedup, saving roughly 1,233 cycles on a minimal service call. The measurement includes both wrappers, dispatch, the increment and the return. The B+tree workload has a different server adapter, handles four-word messages and does more application work per call. Subtracting these one-word medians from the B+tree totals would not isolate a raw switch cost.

## Does the gain depend on large requests?

The three order-controlled boots give eight timed requests at each size (one through eight keys) in each pass. Summing both passes per path at each size, protected RPC used fewer cycles in every one of the 24 size/boot comparisons. Ratios ranged from 1.24× to 1.68×.

Requests for one to four keys took one transfer on either path. Protected RPC saved about 1,001 cycles per request on each boot. Requests for five to eight keys took two transfers and saved 2,232–2,354 cycles per request. This grouping explains why a faster handoff helps small requests as well as larger ones. The same keys and request order repeat on every boot, so these observations do not establish a latency distribution for production traffic. [Per-boot size totals and ratios](by-size.txt)
