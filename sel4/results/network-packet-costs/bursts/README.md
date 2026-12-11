# How packet batching changes the lwIP result

At **16 packets per service call**, ordinary seL4 IPC used fewer cycles than protected RPC on every boot when each binding served 32 packets. Both transports were fastest at 16 packets per call. In this experiment all packets were available immediately, and the comparison charges protected RPC for binding and unbinding once per group of 32.

| Packets per call | Calls for 32 packets | Ordinary IPC cycles/packet | Protected cycles/packet | Protected cycle reduction |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 32 | 8,043 | 7,030 | 12.60% |
| 4 | 8 | 6,150 | 6,102 | 0.78% |
| 16 | 2 | 5,784 | 5,902 | −2.05% |

Entries are medians across three guest boots on one FPGA. Each row in the [per-boot data](cycles.csv) pools two passes per transport in ordinary/protected/protected/ordinary order. Both paths build 32 distinct 64-byte UDP payloads per pass, send one four-word request per burst, and run the same lwIP handler on every packet. The caller checks each echo, checksum and sequence. The first packet and binding operations are included. The timed intervals cover building packets, crossing, processing and verifying replies. Worker creation, diagnostic printing, gaps between calls, device I/O and waiting for packets to arrive are outside those intervals.

The 16-packet case makes just two calls per binding. If binding and unbinding are excluded, the protected path used fewer packet-processing cycles at that width on all three boots. This distinction matters for a worker that stays bound for longer. The [original packet-size sweep](../README.md) used a different guest with one packet per call. Its percentages should be compared within that experiment.

The [guest changes](guest.patch) apply to the network caller and handler in this repository at b6fac8899. Use the isolated, materialized BlackParrot seL4 RPC checkout with the [build changes](build.patch) applied to its CMake file. Place the three patched network files in the test source directory and link the original network server and network CMake module there. Configure RV64 release, fastpath, ASID reuse, local fences, the large test pool, the fixed-only network mode and test SEL4NETWORK0001. The guest used the default zero execution-budget configuration. Run summarize.py with the three burst logs in order to validate the transcripts and reproduce cycles.csv. [Board session and hashes](board.log) · [Boot 1](burst1.log) · [Boot 2](burst2.log) · [Boot 3](burst3.log)

A [fixed-work reuse experiment](reuse/README.md) varies binding frequency while keeping 16 packets per call and 256 packets per pass.
