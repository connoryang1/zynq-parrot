This application turns a compressed access log into a traffic summary while keeping the decompression library in a separate address space. It is the BP-RPC-002 application-level comparison, distinct from the earlier library-call measurements. The same input, report logic and library code will run through hardware RPC and conventional process IPC on one BlackParrot/seL4 platform.

The input is the [Internet Traffic Archive NASA HTTP trace](https://ita.ee.lbl.gov/html/contrib/NASA-HTTP.html), using the first complete-record prefixes below 64 KiB, 256 KiB and 1 MiB. No records are filtered or reordered. The unchanged ASCII is recompressed into a standard zlib stream at level 6; `fixtures.json` pins the original archive and every prefix/encoded hash. The application reports only general traffic totals, status classes and response bytes. It does not analyze host identities.

Before target measurement, the comparison is fixed as follows:

- Narrow IPC and hardware RPC use identical copied-message marshalling and the same one-page shared region, with 1 KiB compressed input and 2 KiB output capacity per decode call.
- Conventional IPC also gets a wider-buffer case: 8 KiB input and 32 KiB output, using a larger mapped region. This prevents the hardware binding's one-page limit from artificially restricting the conventional baseline.
- A direct in-process case is a compute reference, not an isolated baseline.
- Each application job constructs and initializes a fresh worker, processes the complete prefix, formats the same JSON report, finalizes the library and destroys the worker. Setup, binding, processing and cleanup are recorded separately and included in the total.
- The carrier will also bracket caller-process construction and destruction. OS/firmware boot and reading the original archive from a physical disk/network are outside the application interval: this is a memory-resident log-report job.

Expected reports come from an independent Python parser in `testing/make_log_report_fixtures.py`. Native direct/process narrow/process wide functional checks already exercise the complete pipeline. Their timings cannot establish hardware speedup; the paper comparison must use the matched physical platform.

The runtime remains independent of seL4. Its existing test transport hook is used only to connect the unchanged marshalling path to the accepted OS backend. The seL4 carrier is pinned and materialized in a separate build/source tree; this task does not modify the integration agent's checkout, kernel mechanism, shared hardware ABI or RTL.

The predeclared prediction was deliberately open: the hardware path might reduce communication cost while worker construction, decompression and report processing dominated the complete application. A larger-buffer IPC baseline might erase the benefit. The results below retain that distinction between expectation and observation.

The completed [same-platform comparison](../../results/application/README.md) passes all 48 physical application jobs. Hardware saves about 1.6% and 3.3% of complete-job cycles for the 256 KiB and 1 MiB inputs versus the fastest tested IPC profile. The 64 KiB case is dominated by caller lifecycle order effects and has no dependable small-benefit claim. Wide IPC is slower on this target, so the primary comparison uses narrow IPC.

Offline validation passes nine native complete jobs, nine AddressSanitizer/UndefinedBehaviorSanitizer jobs and nine QEMU OS jobs with exact independent reports. QEMU establishes process lifecycle correctness, not hardware performance. The OS carrier explicitly releases shared aliases before owning pages and frees multi-page allocations one page at a time, accommodating the pinned library's teardown and bulk-unmap behavior without changing its kernel or libraries.

Reproduce the native functional comparison with `make -C software -f Makefile.application check-application`. The checked-in fixture arrays and independent reports are sufficient; regenerating them requires the source archive pinned in `fixtures.json` and `testing/make_log_report_fixtures.py`.

For the physical comparison, run `testing/materialize_log_report_carrier.py`, then `testing/configure_log_report_os.py`, `ninja -C /dev/shm/prpc-application-build` and `testing/package_log_report_os.py`. These scripts use isolated sources and the pinned read-only compiler/OS caches documented in their arguments. The packager emits four same-code images whose only difference is the initialized trial-order word. Run `testing/run_log_report_board_session.py --trial N --output <session-directory>` separately for each order, respecting other board users between reservations. A busy reservation exits with status 75 without board interaction. The runner retains the existing common flock across staging, power cycles, readiness, overlay loading, tests and recovery; the maintained board-side program lock remains active.

The result checker requires every expected report, a complete suite/core verdict, exact software/hardware call counts and phase sums matching the complete application interval. `testing/summarize_log_report.py --sessions <parent-of-board-trial0-through-3> --output <results-directory>` produces full-job tables and standalone figures; the figure dependency used for this experiment is Matplotlib 3.7.5. Native and QEMU timing values are never combined with FPGA cycles.
