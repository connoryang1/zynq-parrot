# Repeatability of two-client B+tree throughput

Protected RPC delivered **8.9% higher median aggregate throughput** across both phase orders on three FPGA guest boots (8.86–8.95%). It won in every four-phase block. The median advantage was 10.7% in the first block, when IPC ran first, and 7.0% in the later reversed block. This supports a gain for two clients sharing this service and shows its magnitude varies across the two schedules.

The original image produced 9.7% and 11.1% higher throughput on the two successful repeat boots. The other original-image attempt ended before the workload began. Its raw board log contains a stack-check failure, and the recording wrapper was stopped after its child exited. The failing component is undetermined. The board was power cycled before the next guest. Across five completed boots all 2,048 replies passed. [Incomplete boot](repeat1-board-raw.log)

The experiment used two guest images. The first was the original image, verified against its recorded SHA-256 digest. The second ran the original four-phase workload followed by four phases with the transport order reversed. The two blocks share the same executable, clients, server and warm index. Each block completes 128 verified GETs per transport. Clients yield after each GET, and each protected binding is established before timing. Neither guest records per-lookup timestamps.

Each image had three boot attempts on the same FPGA. The six-boot sequence was original, extended, extended, original, original, extended. Within the extended guest, IPC goes first in the first block and protected RPC goes first in the second. Block position and prior execution therefore remain coupled. Compare each transport pair within the same boot. A throughput ratio above one favors protected RPC.

| Guest | NBF SHA-256 |
|---|---|
| Original | `354936ce5538b65d09d1fe5bb4b41c293befb0f407bcd43d66e3dd416486d1a1` |
| Extended | `ddda49f6db65485025400026942645d27b55089cdb137dc13a56c8f7913c6bd3` |

Apply reverse.patch on top of the original register-server.patch and its prerequisites, using the original configuration. From this directory run `python3 ../../summarize.py repeat[23].log` for the original guest and `python3 compare.py bal?.log` for the extended guest. Both check boot verdicts and reply counts. [Original measurement](../README.md) · [Board session](board.log) · [Repeat boots](repeat.csv) · [Both phase orders](balanced.csv)
