# Binding reuse with 16 ready UDP packets per call

At the fastest packet batch size from the [width sweep](../README.md), keeping the lwIP service bound longer changed which transport won. With 16 calls per binding, protected RPC used 1.18% fewer whole-pass cycles at the median. With two calls per binding it used 3.50% more. Each of three boots showed the same direction at every schedule.

| Calls per binding | Packets per binding | Bindings per 256 packets | Protected cycle reduction, median [range] |
| ---: | ---: | ---: | ---: |
| 2 | 32 | 8 | −3.50% [−3.56%, −3.36%] |
| 8 | 128 | 2 | 0.29% [0.16%, 0.30%] |
| 16 | 256 | 1 | 1.18% [1.09%, 1.21%] |

Every pass processed 256 ready packets with 64-byte UDP payloads in 16 synchronous calls to the same live worker. The protected client released and reinstalled the same binding at the indicated interval. Ordinary IPC used its endpoint throughout. The elapsed timer spanned the entire loop, including the first bind, final unbind, packet generation, lwIP processing, reply and route checks, loop overhead, and reading diagnostic counters. Console output, worker creation and physical network I/O were outside the timer. This follow-up holds the packet batch and amount of work fixed. Its elapsed interval differs from the sum of individual timestamps in the earlier width sweep.

On each boot, each schedule ran in ordinary/protected/protected/ordinary order. The client verified the payloads, checksums, sequence, path and operation counts for 3,072 echoes per boot. The [per-boot totals](cycles.csv) pool the two passes for each transport. All boots used the same guest on one FPGA with the same schedule order.

Apply [the guest change](guest.patch) after the [packet-batching guest](../README.md) and use the same build options. The server still uses the same packet handler. Run the local summarize.py with the three reuse logs in order to validate the guest and regenerate the cycle table. [Board and guest hashes](board.log) · [Boot 1](reuse1.log) · [Boot 2](reuse2.log) · [Boot 3](reuse3.log)
