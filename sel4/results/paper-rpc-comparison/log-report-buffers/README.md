# How much compressed input should the caller pass to zlib?

The log-report client offers zlib an input slice and an output buffer. If the output buffer fills first, the client advances by the number of input bytes consumed. The next call can therefore include compressed bytes that the caller already copied into the previous request. Each processing call on either isolated transport packs the full offered slice into its mailbox. [Application loop](https://github.com/connoryang1/zynq-parrot/blob/3dd8554c2/software/applications/log_report/log_report.c) · [Mailbox packing](https://github.com/connoryang1/zynq-parrot/blob/3dd8554c2/software/runtime/prpc.c)

A native execution counted each offered and consumed slice and checked the complete report against the original oracle. For the 1 MiB log prefix, zlib consumed 105,495 compressed bytes and produced 1,048,512 bytes on every configuration. Holding the output limit at 2 KiB, reducing the input limit from 1,024 to 256 bytes cut the input offered from 522,293 to 131,791 bytes and raised the inflate call count from 512 to 515. At 128 bytes the client repeated no input bytes, but needed 825 calls. The original wide setting (8 KiB input and 32 KiB output) offered 255,784 bytes in 32 inflate calls. Its earlier FPGA slowdown therefore occurred even though it offered fewer total input bytes than the original narrow setting. These are logical byte counts at the library interface. Cache misses, memory-bus traffic and on-core timing require separate measurements. [All 42 verified native reports](bytes.csv)

## Does the smaller input slice change the FPGA result?

Across four order rotations, protected RPC saved a median 4.36% of complete lifetime cycles with 1,024-byte input slices and 4.28% with 256-byte slices. It finished ahead on every boot for both sizes. Each boot produced 32 verified reports across its four settings, for 128 reports in total. Reducing input copied brought a modest improvement to both transports. The small change in their relative performance shows that the original gain on this log survives this particular software optimization.

| Comparison | Processing cycles saved | Complete lifetime cycles saved |
|---|---:|---:|
| Smaller input, ordinary IPC | 0.79% (0.69–0.88%) | 0.68% (−0.48–2.10%) |
| Smaller input, protected RPC | 0.67% (0.65–0.68%) | 0.63% (−0.69–1.95%) |
| Protected versus ordinary, 1,024-byte input | 4.62% (4.56–4.71%) | 4.36% (3.23–5.55%) |
| Protected versus ordinary, 256-byte input | 4.53% (4.43–4.55%) | 4.28% (2.95–5.53%) |

Each entry gives the median within-boot percentage saving and the observed range. The first caller on a boot has lower setup costs in this carrier. Pooling cycles across the four positions gives protected lifetime savings of 4.38% and 4.26% respectively. These comparisons include all eight reports per worker on the same log prefix. [Per-setting cycles](fpga.csv) · [Carrier and image identities](images.json)

## Reproduce the measurements

Run `python3 measure.py > bytes.csv` from this directory in a clone containing the pinned library benchmark commit. The script builds the original zlib plugin and three-fixture log application in a temporary directory. It changes the buffer limits and logs each inflate step. Final reports, total compressed bytes and total output bytes are checked. Direct execution suffices to count what the application offers.

The FPGA comparison uses the original seL4 application carrier and the same 1 MiB log prefix. In a private worktree at `3dd8554c2`, apply [guest.patch](guest.patch), then run the existing `testing/materialize_log_report_carrier.py`, `testing/configure_log_report_os.py` and `testing/package_log_report_os.py` with fresh checkout, carrier, build and package directories. Run Ninja after configuration. Use the default configure mode to select four eight-report tests in the patched guest and rotate their order. Each setting occupies each position once over the four boots. The historical packaging helper has fixed profile labels. Use the actual mapping in the patch and the guest's recorded call routes. Keep the returned ELF and NBF hashes. The R1 bitstream SHA-256 is `b78b54c3e139a8cc44cb803a3424979bc507dcdfc11a67280261d2ac9b3b42bc`.

Each lifetime includes creating and destroying the caller and worker, preparing input and producing eight checked reports. Each transport uses one mailbox page, 2 KiB output buffers and the same application loop. The two software routes use ordinary seL4 endpoint IPC. The two hardware routes use the resident protected worker. Every measured report includes one stream reset in addition to its inflate calls. Two further calls initialize and close the worker once per lifetime. The guest checks each report and records each actual call route.

Run `python3 summarize.py boot?.log.gz > replay.csv` and compare the output to `fpga.csv`. The script checks trial order, every report, actual call routes and the guest and runner verdicts before calculating the table.
