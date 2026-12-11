# Protected RPC across FPGA applications

![FPGA application cycle savings over ordinary seL4 IPC, grouped by timing interval](application-overview.png)

Positive values mean fewer elapsed cycles with protected RPC. Each observation pairs two paths in the same trial. The chart reports median percentage savings computed from cycles, with the full observed range. These experiments use different guest images on a single FPGA board. A pooled average across rows would combine different timing intervals, inputs and software baselines.

| Workload | Timed interval and comparison |
| --- | --- |
| JSON quote worker | 2,048 six-byte records per worker, including setup and teardown. Sequential inputs depend on previous answers. The offline client knows the stream and groups 64 records per call. Six rotated boots per condition. |
| Earthquake report | One or eight reports per worker lifetime. Each report uses the same 64 distinct public GeoJSON records. The number per call is the number of records sent in one request. Both routes parse identical events with jsmn, check each reply and produce the same hourly report. Six rotated boots. |
| zlib log report | Eight verified reports per lifetime, including caller and worker creation, compressed-input mapping and teardown. The software comparator is the faster of two buffer profiles by median cost across four rotations. The 64 KiB range includes a regression. |
| B+tree | 64 measured multi-get requests with a live binding after warmup. Both paths need one round trip per request. Ordinary IPC uses registers for small requests and a shared page for larger ones. Three boots. |
| B+tree with two clients | Two processes share a service on one core. Each issues one GET per call and yields after every lookup. Ordinary IPC uses explicit message registers on both client and server. Both transports include the same scheduling and synchronization work. Binding and worker creation occur before timing. Three boots. |
| lwIP UDP echo | All 33 in-memory packets per sequence, charging hardware binding and unbinding. Worker creation and physical network I/O are outside the interval. Two ordered comparisons per payload on each of three boots. |

The single-client B+tree multi-get saves 22.5% of cycles with a live service. The two-client GET saves 9.6% for its distinct workload. The difference between them cannot isolate the cost of adding a client. Among complete library lifetimes, dependent quotes save 15.7% and the 1 MiB zlib report saves 4.4%. At the fastest tested batch size of two events per call, GeoJSON costs 0.3% extra for one report and saves 3.0% over eight reports per worker. For UDP, savings range from 24.0% on 64-byte payloads to 3.1% on 1,400-byte payloads including binding. Looking only at recurring packets, all three payloads save about 2,400 cycles each, while ordinary packet processing grows from 8,847 to 67,616 cycles. [UDP timing breakdown](../network-packet-costs/README.md)

[Vector figure](application-overview.pdf) · [Individual paired cycles and pinned source paths](application-overview.csv) · [Renderer](application_overview.py). Regenerate with `python3 application_overview.py` and Matplotlib 3.7.5. The renderer reads the pinned commits from the local Git object store. Fetch the library and seL4 experiment branches first if using a fresh single-branch checkout.

The persistent GeoJSON and two-client B+tree measurements used the same protected bitstream. Against a matched FPGA build with the existing hardware contexts, adding protected RPC required 2,378 LUTs and 2,641 registers, with identical block RAM and DSP usage. [Hardware cost, timing and bitstream identity](../asidtag-r3-area/README.md)

## Cost relative to calling in the same process

| Workload and timed interval | Extra cycles with ordinary IPC | Extra cycles with protected RPC |
| --- | ---: | ---: |
| B+tree, 64 requests to an already-running service | 54.85% | 20.12% |
| GeoJSON, processing 512 distinct records with a live parser | 6.99% | 2.50% |
| GeoJSON, complete worker lifetime for those records | 31.16% | 27.40% |

Each entry is the median within-boot percentage increase over the direct in-process implementation. The parser reference in this table is the local RPC adapter. It uses the same two-record messages as the isolated paths. In a [separate guest with a plain in-process C control](https://github.com/connoryang1/zynq-parrot/tree/1081ab8de391f613d5986541c866afaaa2b4fb68/software/results/event-report/distinct-days/plain-local), protected RPC added 41.0% during processing relative to records parsed in place. About 90.9% of the protected parser's extra cycles over direct execution occur outside report processing (median across six boots). That interval includes worker preparation, initialization, close and teardown. A [separate instrumented guest](https://github.com/connoryang1/zynq-parrot/tree/27df3339c95444056837bf92e7cfb488d4423dc3/software/results/event-report/distinct-days/stages) times the process configuration and destruction phases.

Protected RPC removed 63.6% of the measured ordinary IPC overhead over the local B+tree control (range 63.3–63.7%). For the eight-report parser the corresponding figure was 63.8% during processing (55.8–65.8%) and 12.0% over the full lifetime (11.4–12.5%). Each figure is the median across boots of (IPC cycles − protected cycles) / (IPC cycles − direct cycles), using the same interval for all three paths. This metric counts all differences between the tested implementations.

The B+tree direct control runs first and calls the service function locally for each key. Each isolated implementation processes all keys in a request in one round trip. Each boot contributes one direct pass and the mean of the two passes for each isolated path. These are application costs relative to a specific direct implementation. The comparisons include differences in calling conventions, data movement and process setup where timed. [Per-boot cycles](direct-controls.csv) · [Reproduction script](direct_controls.py) · [Parser inputs and rotated guest logs](https://github.com/connoryang1/zynq-parrot/tree/42423bfd2b906f45a2c89458f266de0e2b9c22ce/software/results/event-report/distinct-days) · [B+tree inputs and guest logs](../kvapp-request-size/four-key-copied/register-ipc/shared-page/matched/README.md)

### How much work is already present in a local B+tree request?

| Keys per request | Direct cycles | Ordinary IPC cycles | Protected cycles |
| ---: | ---: | ---: | ---: |
| 1 | 845 | 2,468 | 1,434 |
| 8 | 5,512 | 7,064 | 5,682 |

Each cell is the median over three boots of mean cycles per complete request. Each pass contains eight requests of each size. The direct path was measured once per boot and each isolated path twice. For the move from one to eight keys, the direct path added 4,105–4,674 cycles per request within a boot, while ordinary IPC added 4,559–4,601. Both isolated paths used one round trip at either size. This places the cost of handling more keys on the same scale as the observed growth in isolated request time.

At eight keys, the protected path was 2.8–17.7% above direct execution across boots. The spread matters because the local control always ran first and used one local lookup call per key. Differences from that control include changes in batching and code execution as well as the transition. Regenerate the [per-boot results for all eight sizes](direct-controls-by-size.csv) with `python3 direct_controls.py --btree-sizes`.

## Register-message and batching experiments

![RPC speedups for JSON and B+tree](rpc-comparison.png)

Each point is the median ratio of ordinary IPC cycles to protected RPC cycles, paired within each FPGA guest boot. Whiskers span the observed minimum and maximum. The dashed line marks equal time. The panels use different vertical scales.

**a. JSON.** Each worker parses a stream of small records. The dependent client checks each answer before choosing the next input. The offline client knows the inputs ahead of time and batches 16 per call. Both paths include worker creation, setup, processing and teardown. Each point covers six guest boots with rotated backend order. The 64-record result uses the earlier guest, and each longer lifetime uses its own build. At 2,048 records the sequential worker saves 15.7% of lifetime cycles, while offline batching leaves a 1.0% saving.

**b. B+tree.** The diamond and triangle series use one protected call per key. The circle uses the generic protected interface with up to four keys per call. Software sends one key, the whole request, or up to four keys per IPC. The four-key limit keeps each message within the RISC-V seL4 message registers and gives the fastest software baseline plotted here, with a median checked-RPC speedup of 1.095×. Within each of three boots all paths process the same 288 measured lookups and match the same checksum. Timings include request parsing and response formatting after warmup. Binding and worker setup occur outside this interval. On the same boots, the generic protected interface reaches 0.995× against four-key IPC. Each interface uses its own measured total as the denominator for all three software comparisons. The two batched software paths each use the mean of two passes in counterbalanced order. Scalar software and the two scalar protected paths ran in fixed positions. The four-key circle uses a separate three-boot guest with the same request stream, an IPC/RPC/RPC/IPC order and identical batching on both transports. The circle uses the faster ordinary seL4 client and server with explicit message registers; its median is 1.379×. The corresponding run with the conventional IPC-buffer calls yielded 1.402×.

A later [shared-page IPC measurement](../kvapp-request-size/four-key-copied/register-ipc/shared-page) brings the full-mix speedup to 1.192× by serving larger requests in one round trip. The figure shows the register-message comparisons.

[Vector figure](rpc-comparison.pdf) · [Paired cycles](paired-cycles.csv). Run `python3 render.py` with Matplotlib 3.7 and the pinned Git revisions available locally to regenerate the panel and data. The JSON point estimates come from the public library API. The B+tree points compare the generic and checked word APIs.
