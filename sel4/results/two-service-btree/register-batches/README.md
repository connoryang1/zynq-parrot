# Can batching move the two-service crossover?

Yes. Four keys per call was the fastest tested policy for both ordinary IPC and protected RPC in every paired pass. With four-key batches, ordinary IPC won at 4, 8 and 16 consecutive lookups per worker. At 32 lookups, protected RPC delivered **5.7% higher median throughput** (4.4–8.7%). At one key per call, protected RPC first won at 8 lookups per worker. In both cases the first winning point tested made eight calls per hardware binding.

![Protected RPC throughput relative to ordinary IPC for one and four keys per call](service-batching.png)

| Consecutive lookups per worker | Calls per binding, four-key batches | Protected / ordinary throughput, one key | Protected / ordinary throughput, four keys |
| ---: | ---: | ---: | ---: |
| 4 | 1 | 0.712× | 0.325× |
| 8 | 2 | 1.060× | 0.524× |
| 16 | 4 | 1.422× | 0.803× |
| 32 | 8 | 1.698× | 1.057× |

Each point is the median of six paired ratios across two opposite orders on each of three FPGA boots. Whiskers show the full range. The caller alternates between two live seL4 address spaces. Each timed sequence queries 64 keys, half from each worker, in the same order on both paths. A worker-specific tag is checked on every returned value. The data fits in the four message registers. Both transports call the same B+tree lookup function, and the timer charges the initial bind, every change of binding and final unbind on the protected path. Across the three boots all 6,144 timed lookup results passed. The experiment assumes the caller has the next four keys available and preserves their order. It omits worker startup and larger shared-memory batches.

This guest uses the public protected-call API for both batch sizes and ordinary seL4 register IPC for both software controls. Use comparisons within this image for the effect of batching. The [earlier single-key experiment](../README.md) used an in-place protected-call wrapper. An initial four-key guest using that wrapper failed a correctness check and was excluded. The underlying cause of that failed check remains unresolved. [Excluded trial and guest change](initial-run/README.md)

Apply [the guest change](guest.patch) to the parent two-service experiment. Run `python3 summarize.py regshard?.log` here to regenerate the [paired cycles](comparison.csv). Run `python3 plot.py` with Matplotlib to regenerate the [vector figure](service-batching.pdf). [Board and guest hashes](board.log) · [Boot 1](regshard1.log) · [Boot 2](regshard2.log) · [Boot 3](regshard3.log)

A [follow-up prediction and FPGA test](reuse-model/README.md) found that seven calls per binding was close to parity at both widths. At eight calls protected RPC won every paired comparison.
