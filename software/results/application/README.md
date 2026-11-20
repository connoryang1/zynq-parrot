This directory records the BP-RPC-002 complete-application comparison on one FPGA and OS. The application decompresses a cached access-log stream using isolated, unchanged zlib, parses every record and publishes a JSON traffic report. These measurements are separate from the earlier library-operation layout improvements.

Hardware RPC saves a median 1.61% and 3.28% of complete-job cycles for the 256 KiB and 1 MiB prefixes relative to matched narrow IPC, the fastest tested conventional profile. The 64 KiB job has no dependable small-benefit result because caller lifecycle order effects dominate its observed differences. This is modest application-level value, substantially smaller than the earlier approximately 40% improvement over our own older runtime layout.

The fixed inputs are the first complete-record prefixes below 64 KiB, 256 KiB and 1 MiB of the [NASA July 1995 HTTP trace](https://ita.ee.lbl.gov/html/contrib/NASA-HTTP.html), with no record filtering or reordering. `software/applications/log_report/fixtures.json` pins the archive, original prefixes, encoded streams and independently generated reports.

| Prefix ceiling | Actual input bytes | Compressed bytes | Records | Narrow / wide runtime calls |
|---|---:|---:|---:|---:|
| 64 KiB | 65,459 | 7,223 | 601 | 35 / 5 |
| 256 KiB | 262,039 | 26,543 | 2,391 | 131 / 11 |
| 1 MiB | 1,048,512 | 105,495 | 9,479 | 515 / 35 |

Calls include initialization, stream reset, all decode chunks and finalization. Matched IPC and hardware use 1 KiB input / 2 KiB output chunks and a one-page mailbox. Wide IPC uses 8 KiB input / 32 KiB output and a 17-page mailbox, covering the configured 65,536-byte payload limit plus the 120-byte header. Direct execution is an unisolated compute reference. The best tested conventional baseline is selected from both IPC profiles; this is not an exhaustive buffer-size optimization.

The same application and library run on the accepted descriptor-v1 BlackParrot/seL4 carrier. Both isolated paths create the same separate worker address space, use the same copied-envelope runtime and invoke the same dispatcher. The evaluation transport hook connects the existing runtime to the real hardware or ordinary process Call/ReplyRecv backend, with forced route selection and checked call counts. QEMU runs only the direct and IPC cases. The reusable runtime has no seL4 dependency, and this experiment changes no shared hardware ABI or RTL.

Each job starts before caller-process construction and ends after caller teardown and input-page cleanup. It includes mapping/copying the actual compressed input, worker construction, shared buffers, hardware binding where applicable, library initialization, complete decoding/parsing/report generation, finalization, unbinding and worker destruction. The report is published in memory inside the interval; console printing follows it. OS/firmware boot and external disk/network input are excluded. These are memory-resident batch jobs with fresh callers and workers, not a measurement of amortized long-lived-worker service.

Four images run the twelve case/path combinations in four rotations of whole three-size mode groups. Their code is byte-identical: the NBFs differ only in one initialized order word. Each physical session holds the existing exclusive `/home/coyang/fpga-artifacts/pynq-session.lock` through staging, power cycles, readiness, overlay loading, control/application tests and recovery. The maintained board-side program lock remains active. After the OS finishes through SBI shutdown, the runner power-cycles, waits for readiness, restages/reloads the exact overlay and passes a final control before releasing the reservation. Sessions release between trials so other agents can reserve the board.

The application checkpoint is `9a2b24fbe5d82435319b06961814978fdbfa51ea`; the accepted OS carrier is `a0d6756c0fd81f1b4f6b0ff9c714be24e20dc727`. The bitstream SHA-256 is `b78b54c3e139a8cc44cb803a3424979bc507dcdfc11a67280261d2ac9b3b42bc`; the reviewed board runner is `2dd9c411614af25025b0b3770fba133c35f3652ad0fa6bf51786a3754a217c30`. Durable exact ELFs, firmware, NBFs and generated carrier sources remain under `logs/protected-library-application-20261120/`, pinned by the retained manifests. The first preflight's mismatched post-boot overlay launched no application and contributes no samples.

Validation requires exact independent JSON reports, all expected case/path pairs, complete guest/core verdicts, route counts, and phase sums consistent with the full job interval. Native, AddressSanitizer/UndefinedBehaviorSanitizer and QEMU each pass all nine applicable complete jobs; native/QEMU timing is excluded from FPGA comparisons. The checker also rejects wrong reports, missing jobs, wrong routes and missing completion verdicts.

All 48 physical application jobs pass, with 2,724 hardware calls and 2,928 ordinary IPC calls. The table gives median complete-job costs in millions of cycles. Percentages are computed within each trial and then summarized, so they need not equal the ratio of the independently calculated cycle medians.

| Prefix ceiling | Direct reference | Narrow IPC | Hardware RPC | Wide IPC | Paired hardware saving vs narrow IPC, median [range] |
|---|---:|---:|---:|---:|---:|
| 64 KiB | 19.317 | 24.920 | 24.831 | 25.512 | 0.54% [-23.31%, +19.26%] |
| 256 KiB | 27.177 | 34.552 | 33.999 | 35.971 | 1.61% [1.26%, 1.87%] |
| 1 MiB | 58.573 | 73.176 | 70.725 | 77.809 | 3.28% [3.20%, 3.65%] |

The wider IPC case makes fewer calls but is slower on this target; its cause is unmeasured. Consequently the primary comparison uses narrow IPC, rather than presenting the larger saving against wide IPC as the application benefit. Application processing alone improves by approximately 5% versus narrow IPC, but complete caller and worker lifecycle costs dilute that saving. For the 1 MiB hardware job, caller/input lifecycle costs are approximately 18 million cycles and worker lifecycle costs approximately 5 million cycles, in addition to approximately 48 million processing cycles.

The first 64 KiB job of each boot has a caller/input lifecycle interval near 11.9 million cycles, versus approximately 16.6 million for later 64 KiB jobs. Its processing interval stays almost constant for a given path. Each path occupies that first position once, but the resulting per-trial total-cost comparisons range from a 23.3% regression to a 19.3% saving. The responsible allocator/OS mechanism was not isolated, and these observations do not support a dependable small-job speedup claim.

[Complete-job plots](complete-job.pdf) show medians and the full observed range of four trials; [phase plots](job-phases.pdf) show mean components that sum to mean complete-job cost. These are observed ranges, not confidence intervals. [Every job](jobs.csv), [summary statistics](summary.json), [source/image provenance](provenance.json), [image hashes](images.json) and the raw per-trial transcripts are retained here; `evidence.sha256` pins the complete evidence set. Exact durable firmware and NBF locations are recorded in those manifests.

This one trace and decompression pipeline cannot establish broad application speedups, transparent arbitrary C interfaces, blocking, nesting or unbounded execution. A long-lived worker processing multiple jobs could amortize startup differently; it was not measured. The result supports a functioning reusable runtime and a small same-platform end-to-end improvement for the larger jobs, with explicit limits.
