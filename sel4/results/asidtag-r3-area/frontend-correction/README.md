# Corrected R3 implementation and matched normal-call replay

Start from the [routed R3 carrier](https://github.com/connoryang1/zynq-parrot/commit/20403e75d4b8c654bec6026739ea71626eb18470) and the corresponding processor at e232bc1cf5ea81661b3e1d7252ff2d7e9f624e86. Apply the [published front-end correction](https://github.com/connoryang1/black-parrot/commit/45042bbb4d4349d38c77f7a67b41df6860a3d96e) to that processor. The stable Git patch ID for the backport and upstream change is 200c196416f1bafd12c3264f093f6ed7fa183e3d. The only carrier change is the processor gitlink. Reuse the explicit R3 seL4 configuration, Vivado 2024.2, eight build threads, default clock target and original dependency revisions.

First run an ordinary checked hardware call on the corrected full-core model. For the physical comparison, require a routed bitstream meeting setup and hold timing, record area and bitstream identity, and replay the six original [paced JSON guest images](../../paper-rpc-comparison/independent-clients/paced/images.json) without recompiling the application. Compare the median paired p99 reduction against ordinary IPC at each arrival rate with the original six R3 boots. The replay measures normal application behavior on the corrected implementation. Establishing that all protection transitions are safe requires additional evidence.

To cover the library embedding without seL4, also repeat the [USGS catalog parser](../../matched-monitor/parser/catalog/README.md) in the same board reservation. Check the two parser image hashes against the original board record and run three paired-local/hardware and three software-monitor guests in the original alternating order. Report cycles per verified parse on each path and the difference between hardware and the monitor. This control uses the same input records, service instructions, guest binaries and timing calculation as the R3 catalog measurement.

Before programming the board, run `python3 check-routed-timing.py /path/to/summary.txt` on the final Vivado build summary. It checks that setup and hold both have measured endpoints, zero failing endpoints and nonnegative worst slack.

The [reference table](original-summary.csv) records per-path cycles and the original range across repetitions. The [analysis](summarize-replay.py) takes the catalog parser cycle table and the paced JSON latency table in that order. It uses both hardware passes per paired parser guest and compares seL4 p99 within each boot. Run it on each implementation’s validated tables separately. Its ranges describe variation on the FPGA used for the experiment.

## Routed implementation

The [corrected package](black_parrot_bd_1.zynq.pynqz2.tar.xz.b64) contains the bitstream, hardware handoff and address map used by the board runner. Its SHA-256 is `273647f1a822ad3fc2244932cea89b1a5c14761a097efa2bcb4521dcfc0e7630`, and the extracted bitstream SHA-256 is `4aa9b7981589060eddddd356421e6ac8d1ba84baa75167c7e75ad67ac02b657a`. The build used the [pinned source revisions](revisions.txt). All 78,404 routable nets were fully routed. Final setup and hold slack were +0.149 ns and +0.021 ns, with zero failing endpoints. The corrected design used 47,884 LUTs, 24,668 registers, 88 block RAM tiles and 11 DSPs. Relative to the original R3 build, placement used 103 more LUTs and 18 more registers. [Vivado summary](vivado.txt) · [Route status](route-status.rpt) · [Original R3 implementation](../protected-vivado.txt)

## Matched FPGA replay

All twelve guests passed on the corrected bitstream in one board reservation. The board verified the six original paced seL4 images and the two original bare-metal parser images before execution. The parser ran three paired local/hardware guests alternating with three monitor guests. Each seL4 guest ran direct, ordinary endpoint IPC and protected calls at both rates. Every one of its six boot orders gave a lower p99 with protected calls at each rate. [Image verification and boot order](replay/board.log) · [Guest transcripts and derived tables](replay)

| Measurement | Original R3 | Corrected R3 |
|---|---:|---:|
| Catalog parser, local / hardware / software monitor (median cycles per parse) | 20,840 / 20,850 / 21,060 | 20,840 / 20,850 / 21,060 |
| Monitor minus hardware (median cycles saved per parse) | 210.05 | 209.91 |
| seL4 p99, one arrival every 12,000 cycles (median IPC / protected cycles) | 10,958 / 9,321 | 10,989 / 8,942 |
| Median paired p99 reduction at that rate (range across six boots) | 15.14% (13.84–21.54%) | 18.57% (13.97–22.50%) |
| seL4 p99, one arrival every 4,500 cycles (median IPC / protected cycles) | 31,676 / 22,662 | 31,376 / 22,880 |
| Median paired p99 reduction at that rate (range across six boots) | 28.46% (25.93–30.11%) | 27.22% (24.00–28.93%) |

Each percentage uses IPC and protected observations within the same boot. The revision columns summarize separate board sessions. Both workloads retained their measured benefit. The overlapping boot ranges leave the difference between revisions unresolved. These normal workloads measure performance and checked output on the corrected hardware. [Original summary](original-summary.csv) · [Corrected summary](replay/summary.csv)

## Simulation

The [carrier](https://github.com/connoryang1/zynq-parrot/commit/59cdc6eb216863a200e5b2fef5d706a2605eaf14) pins the [corrected R3 processor](https://github.com/connoryang1/black-parrot/commit/99a8c062a4e317beb511b815b536f6d00dc00cee). A fresh Verilator build with the static seL4 configuration passed the existing `mt_protected_rpc_hardware_test` guest. Both core and host emitted their pass markers. After the verdict the simulator reported a GPIO teardown assertion, which its existing run checker recognizes as a post-verdict shutdown condition. This smoke test exercises the ordinary hardware call path. It does not measure the corrected image on the FPGA.

Reproduce with `make -C testing run-mt_protected_rpc_hardware_test CFG=e_bp_unicore_zynqparrot_sel4_cfg NUM_THREADS=2 NUM_CONTEXTS=4 VERILATOR_BUILD_JOBS=12` in a prepared private checkout of the pinned carrier. [Filtered simulator transcript](sim.log.gz)

A second full-core model built from the unmodified R3 revision ran the **same guest image** (SHA-256 `0f85ad3162d46a319487aaa02497022207edf2c6bb9749bc155fac97ee4236b7`). Both generated configurations select the static seL4 processor. The original and corrected models reported identical first and repeated costs: 397 and 60 simulated cycles for the protected call, and 250 and 31 for the local call. Both passed the guest and host checks before reporting the same GPIO teardown assertion. This single repeat tests one arithmetic request on a deterministic model. The board workload replay supplies the physical comparison. [Original model transcript](sim-original.log.gz) · [Corrected model transcript](sim.log.gz)

Both 90-minute full-core simulations of the paired catalog guest ended after 2,447,641 retired instructions. Neither emitted a batch timing row or a guest completion marker. The simulator printed its host pass marker during timeout shutdown. The [run records](catalog-simulation.csv) therefore supply no application timing or correctness verdict for either model. In a separate run, each model also executed the original software-monitor guest with the same 90-minute limit. Both reported 19,592 retired instructions and neither reached a guest verdict or emitted a timing row. Both catalog comparisons therefore depend on the physical board replay.
