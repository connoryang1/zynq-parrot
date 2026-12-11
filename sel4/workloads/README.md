This directory contains a reproducible userspace networking workload for the
hardware-thread facility. It uses an unmodified, pinned lwIP stack and keeps
protocol processing, transport costs, and unmeasured physical-network costs
distinct.

# lwIP UDP service workload

The primary overhead comparison is now the [direct-execution reference](DIRECT_REFERENCE.md)
from approved BP-SEL4-004. The earlier IPC/hardware ratios below remain a
comparison between isolated paths and cannot measure overhead relative to
unprotected execution.

The caller constructs a sequenced IPv4/UDP request, invokes a separate userspace
server, and independently checks the emitted reply's addresses, ports, lengths,
checksums, and payload. The server uses lwIP's raw UDP API and an in-memory IP
interface: packet allocation/copy, IPv4/UDP receive, checksum validation, echo
callback, reply generation, output copy, and packet release execute normally.
Payload sizes are 64, 512, and 1,400 bytes; every request changes the payload.

The stack is pinned to upstream lwIP 2.2.1 commit
`77dcd25a72509eb83f72b033d219b1d40cd8eb95`. Its source and license are in
`vendor/lwip`; `manifest.json` checks every retained upstream file. The local
`lwip_udp` port enables checksum checking/generation, raw single-owner UDP, and
bounded static pools. It disables TCP, socket/netconn APIs, timers, and Ethernet.
It initializes the stack once and releases its PCB/interface at teardown.

Reproduce the host correctness gate from the repository root:

```sh
scripts/sel4/test_network_workload.sh
python3 -m unittest testing/test_sel4_network.py
```

The host gate executes 8,256 packet operations across 32 cleanup/reinitialization
cycles, including odd-size checksum coverage. The separate-process seL4 QEMU
carrier passes 198 operations; its timing values are emulator diagnostics.

Configure the dedicated BlackParrot carrier with:

```sh
SEL4_RPC_NETWORK=ON SEL4_NETWORK_FIXED_ONLY=ON \
  scripts/sel4/configure_blackparrot_rpc.sh SEL4_CHECKOUT BUILD_DIR
ninja -C BUILD_DIR
```

`SEL4_NETWORK_FIXED_ONLY=ON` selects ordinary IPC / fixed / fixed / ordinary IPC,
33 calls per path and payload, for 396 complete operations. It requires only
the accepted V2 hardware. With the option off, the order is ordinary IPC /
fixed / resume / resume / fixed / ordinary IPC, for 594 operations; that image
requires the experimental V3 continuation hardware. Every batch has one
explicit bootstrap sample and 32 recurring samples. Hardware paths are forced;
an ineligible call fails the gate rather than silently changing transport.

Every operation interval includes packet construction, request encoding, the
complete RPC and stack work, and independent reply validation. Raw component
intervals sum to that total. Process/stack setup, hardware binding/unbinding,
and teardown are measured separately. Console output occurs outside operation
intervals. Analyze full physical transcripts with
`scripts/sel4/analyze_network.py --physical-fixed-only` or `--physical`;
use `--qemu` for the ordinary-IPC correctness carrier.

The standalone `mt_protected_rpc_network_benchmark` uses actual C RPC wrappers,
the same service and stack, and fixed / resume / resume / fixed order. It is
traced mechanism evidence with shared identity mappings, not a seL4 isolation
or FPGA performance result. Its analyzer mode is `--standalone-simulation`.

NIC input, DMA, Ethernet framing, driver interrupts/waits, socket blocking,
wire latency, and externally delivered packet throughput are outside this
experiment. Existing synchronous bounded-service requirements, interrupt
deferral, and caller CPU accounting still apply. The workload adds no RTL or
network-specific hardware acceleration.

## Physical fixed-entry control

Three PYNQ-Z2 repetitions pass all 1,188 operations and all three tests per
repetition, with core/host PASS and runner exit zero. Each repetition loads
the same qualified overlay; one exclusive shared reservation covers the
complete session and is released afterward. Route `3e74793d` / BlackParrot
`db24e3bae` is the accepted V2 hardware, separate from the pending V3 route.

| UDP payload | Paired recurring speedup | 33 operations plus BIND/UNBIND |
| --- | ---: | ---: |
| 64 bytes | 1.3965x | 1.3164x |
| 512 bytes | 1.0839x | 1.0784x |
| 1,400 bytes | 1.0433x | 1.0322x |

Values are medians of six forward/reverse paired ratios across three
repetitions. All first samples remain in raw evidence; recurring ratios use
32 later calls per slot. Batch ratios include all 33 operations plus the
measured hardware binding and unbinding. Shared process/stack setup and
cleanup are recorded separately, about 2.56/1.19 million cycles per comparison;
separate per-route process lifetimes are unmeasured. Larger payloads spend
more time constructing/checking packet data, so the full-operation benefit
shrinks. Component medians do not sum to total-latency medians.

Reproduce the source-hashed summary with:

```sh
python3 scripts/sel4/summarize_network.py \
  sel4/results/sel4-network-fixed-fpga-trial1.log \
  sel4/results/sel4-network-fixed-fpga-trial2.log \
  sel4/results/sel4-network-fixed-fpga-trial3.log
```

`sel4/results/sel4-network-fixed-validation.json` pins package, bitstream,
program, runner, sources and the released session. The retained-thread
standalone pilot also completes all 36 real-stack operations; its 0.033–0.322%
paired recurring reductions are low-sample simulation diagnostics, not an
additional physical speedup. V3 FPGA network comparison remains pending.

### Where the recurring cycles go

The caller timestamps entry into its RPC wrapper and return from it. The server timestamps the start and end of service work. The two intervals between caller and server timestamps cover the outward and return handoffs, including wrapper code. Summing the recorded intervals before dividing gives an additive breakdown of elapsed cycles. Each row covers 192 recurring operations per transport across the three boots.

| UDP payload | Ordinary IPC handoff cycles (% of operation) | Protected handoff cycles (% of operation) | Whole-operation cycles saved | Cycles saved in handoffs |
| --- | ---: | ---: | ---: | ---: |
| 64 bytes | 2,730 (30.9%) | 792 (12.4%) | 2,446 | 1,938 |
| 512 bytes | 2,759 (9.6%) | 827 (3.2%) | 2,394 | 1,932 |
| 1,400 bytes | 2,793 (4.1%) | 1,902 (2.9%) | 2,445 | 891 |

These are arithmetic means including long-latency observations. Ordinary IPC handoffs took roughly the same cycles at each payload size, while the mean complete operation grew from 8,847 to 67,616 cycles. The measured handoff intervals account for 79% and 81% of the elapsed-cycle difference at 64 and 512 bytes. At 1,400 bytes they account for 36%. The outward transfer still saved 991 cycles on average, but the protected return interval cost 100 more. Other differences appeared in stack work, packet construction and reply checks. These timestamps locate where the differences appeared without identifying their microarchitectural cause. [Cycle sums by payload and transport](../results/sel4-network-fixed-fpga-summary.json)
