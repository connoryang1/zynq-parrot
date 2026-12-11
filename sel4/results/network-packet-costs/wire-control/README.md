# Ethernet reachability on the seL4 FPGA board

The Ethernet jack used for this measurement is attached to the board's ARM processing system. ARM Linux reported eth0 up, with driver macb, device-tree compatible cdns,zynq-gem, and a 100 Mb/s full-duplex link. On the protected R3 image (bitstream SHA-256 starting 34d3f78c), the only programmable-logic master address range into the processing system listed in the hardware handoff is HP0_DDR_LOWOCM. The two GP register windows are mastered in the opposite direction. The guest's BlackParrot device tree describes RAM and the core-local interrupt controller. The current guest has no direct register route to the ARM Ethernet controller. The board's existing host access to shared DRAM makes a software relay a candidate for a future experiment. Its handoff, synchronization, cache behavior and overhead would need measurement.

[Extracted handoff address ranges](routes.csv) · [BlackParrot device tree](../../../../sel4/platform/blackparrot/kernel/blackparrot.dts) · [FPGA DRAM address translation](../../../../cosim/black-parrot-example/v/top_zynq.sv) · [Host-side DRAM allocation and polling](../../../../cosim/black-parrot-example/ps.cpp)

## Measured host-to-board control

A UDP client in the build VM sent one request at a time to a temporary echo process on ARM Linux, using the board's management network. It checked every reply before starting the next request. For each payload size we rotated the test order across three rounds, discarding eight warmups and retaining 128 RTTs per round. The VM reached the board through a gateway. This test includes VM and ARM scheduling, both Python socket endpoints, both network stacks, drivers and the network path. It excludes BlackParrot and seL4 entirely.

| UDP payload | Median RTT across round medians | Range of round medians | Range of round p99 |
| ---: | ---: | ---: | ---: |
| 64 bytes | 1.93 ms | 1.89–2.05 ms | 3.20–3.70 ms |
| 256 bytes | 1.93 ms | 1.87–1.98 ms | 4.20–4.41 ms |
| 1,400 bytes | 2.17 ms | 2.16–2.20 ms | 4.19–4.64 ms |

Each p99 uses the nearest rank. The 1,152 measured requests had matching replies. The control characterizes the available test path. Its RTT cannot be added to the guest-only measurement to estimate an integrated speedup: the two experiments have different stacks, request paths and queueing.

Run measure.py with the ARM SSH destination while holding the shared board reservation. The server binds an ephemeral UDP port, checks the sender and run identifier, and exits after the fixed request count or inactivity timeout. [Raw round trips](rtt.csv) · [Measurement code](measure.py)

The address table was extracted from the R3 package's hardware handoff (SHA-256 91f7a75e69af96f7dd557b968ea0c30f3ce69e0f98fdb8e111524d2460c3cba5). The generated UDP guest device-tree binary had SHA-256 65172eb52cedeb1d48f28f2271e8146f9103f7a44f13e4351479812f3121e5b2.
