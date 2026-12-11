# Work per library call in two complete FPGA applications

Why did protected RPC save 15.7% of a sequential JSON worker's lifetime and only 4.4% for the 1 MiB zlib report? Their ordinary IPC paths spent very different amounts of time processing each library call. The report did substantially more work between calls, including decompression and computing the report. The table divides the entire timed processing interval by the number of library calls made during that interval. The timings include application and library work, transport, and effects on caches. They cannot isolate raw IPC instruction latency.

| Application and input | Processing calls per lifetime | IPC processing cycles per call | Cycles saved per call | Whole-lifetime IPC/RPC |
| --- | ---: | ---: | ---: | ---: |
| JSON, dependent records | 2,048 | 8,107 | 1,650 | 1.187× |
| JSON, offline batches of 16 | 128 | 49,661 | 1,794 | 1.010× |
| zlib log report, 64 KiB | 264 | 98,184 | 4,653 | 1.025× |
| zlib log report, 256 KiB | 1,032 | 97,167 | 4,533 | 1.039× |
| zlib log report, 1 MiB | 4,104 | 97,241 | 4,570 | 1.046× |

Each entry is a median of paired trial observations. JSON processed the same 2,048 records in both profiles. Batching reduced the number of opportunities to save time sixteenfold. Hardware also spent about 114,000–122,000 more cycles outside the processing interval than IPC (medians for these two profiles). For zlib the 1 MiB direct in-process control averaged 79,438 processing cycles per call, compared with 3,313 for sequential JSON. This difference helps explain why a larger absolute saving per zlib call translated into a smaller percentage of the job.

JSON used six rotated r3 FPGA guest boots per profile. zlib used four rotations on its earlier physical carrier with eight complete reports per lifetime. The zlib comparison selects narrow IPC to match call counts, buffers and operations to hardware. For 64 KiB the faster of the two IPC buffer configurations can beat hardware in an individual rotation. The two applications used different images and adapters, so these paired costs characterize the evaluated workloads and cannot establish that one transport implementation has intrinsically faster calls.

The calculation uses processing calls only and excludes INIT and CLOSE from the denominator. The final column includes them along with worker setup and teardown. Source records and validation are retained for the [JSON workers](../json-quote/worker-lifetimes/README.md) and [zlib workers](../persistent/README.md). Reproduce the [paired observations](paired.csv) with `python3 analyze.py > paired.csv` in this directory.

## How close does the protected worker come to an in-process call?

For each trial we compare the three processing intervals for the same input. The share of the IPC gap recovered is (IPC − protected) / (IPC − direct). The last column divides protected processing cycles by direct processing cycles. Each value is a median of within-trial ratios. These intervals exclude worker setup and teardown.

| Application | Share of IPC gap recovered | Protected / direct processing cycles |
| --- | ---: | ---: |
| JSON, dependent records | 34.4% | 1.948× |
| JSON, batches of 16 | 30.6% | 1.094× |
| zlib, 64 KiB reports | 27.0% | 1.155× |
| zlib, 256 KiB reports | 25.8% | 1.163× |
| zlib, 1 MiB reports | 25.7% | 1.166× |

Dependent JSON gains the most relative to ordinary IPC, yet its protected worker still takes almost twice the processing cycles of its direct control. Batching brings both isolated JSON paths closer to the direct control. The remaining gaps include differences in the complete software paths and cache behavior. This comparison does not attribute them to particular instructions.

## Does a larger IPC buffer help the log-report application?

With eight reports per worker, the 1 MiB log prefix required 4,104 processing calls through narrow IPC and only 264 through wide IPC. Yet wide IPC took 8.93–8.98% more processing cycles and 8.56–8.61% more complete lifetime cycles on the four boots. Across all three sizes and four boots, wide IPC always took longer during processing. Its one lifetime win was on a 64 KiB input. The profiles change both the amount of data passed per call and the mailbox footprint. These measurements do not establish which operation accounts for the difference.

The original comparison selected one software profile per input across rotations. Giving software its faster observed *complete lifetime* separately on every rotation left the 256 KiB and 1 MiB median protected savings at 3.79% and 4.42%. At 64 KiB, hardware won two rotations and lost two. The median moved from a 2.45% saving against narrow IPC to a 0.96% slowdown against that retrospective choice. The comparison uses the same eight verified reports in all modes and excludes INIT and CLOSE only from the processing call counts. [Paired observations](zlib-buffers.csv) · [Recompute from the four board records](zlib_buffers.py)
