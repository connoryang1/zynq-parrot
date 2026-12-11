# One client alternating between two B+tree services

With two running workers in separate seL4 address spaces, ordinary register IPC won all six comparisons when the client changed workers every four GETs. Protected RPC won all six when it changed workers every eight GETs, with **15.0% higher median throughput**. At sixteen GETs per worker it delivered **58.5% higher median throughput**. These are individual, synchronous one-key calls, and every reply is checked. Each change of hardware binding is inside the timer.

| Consecutive GETs per binding | Same worker, IPC/protected | Alternating workers, IPC/protected |
| ---: | ---: | ---: |
| 1 | 0.213× (0.206–0.215) | 0.269× (0.262–0.270) |
| 4 | 0.676× (0.671–0.688) | 0.756× (0.746–0.767) |
| 8 | 1.048× (1.004–1.054) | 1.150× (1.123–1.167) |
| 16 | 1.496× (1.437–1.537) | 1.585× (1.542–1.638) |
| 32 | 1.867× (1.773–1.953) | 1.995× (1.937–2.053) |

Each entry is the median within-pass throughput ratio and the range over two pass orders on each of three FPGA boots. The same-worker control renews the binding at the same frequency. Alternating increased median elapsed cycles for both paths. For example, at eight GETs per binding, ordinary IPC went from 1,781 to 1,992 cycles per GET and protected RPC went from 1,700 to 1,735. The larger relative speedup with two workers reflects a larger slowdown for IPC. The timing does not isolate cache or translation effects.

The client creates two separate server processes, each owning a 2,048-key tree, its own endpoint, and a worker-specific value tag. Both transports use the same service lookup and badge check. The client precomputes expected values and warms both workers before timing. Each measured sequence makes 64 distinct GETs, with 32 reaching each worker in alternating mode. The caller checks every reply against the expected value for that worker. All three boots together checked 7,680 timed replies. Ordinary IPC uses explicit message registers for Call and ReplyRecv. Protected RPC includes its initial bind, every unbind and rebind, and the final unbind. Loop, timing and result checks are included on both paths. Worker creation, index construction and teardown precede or follow timing. Both workers execute the same program on one core. This experiment measures service switching with warmed indexes, rather than cold startup or a full database transaction.

Apply [the benchmark patch](guest.patch) to the [matched-page guest sources](../kvapp-request-size/four-key-copied/register-ipc/shared-page/matched/README.md). The guest selects the two-worker workload for the FPGA test. The three boots used the same guest image and bitstream. Run `python3 summarize.py shards?.log` here to regenerate the [per-pass results](comparison.csv). [Board and image hashes](board.log) · [Boot 1](shards1.log) · [Boot 2](shards2.log) · [Boot 3](shards3.log)

A [matched four-key batching experiment](register-batches/README.md) uses both transports' message registers and measures the crossover when consecutive keys are available together.
