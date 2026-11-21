This directory contains a reproducible userspace networking workload for the
hardware-thread facility. It uses an unmodified, pinned lwIP stack and keeps
protocol processing, transport costs, and unmeasured physical-network costs
distinct.

# lwIP UDP service workload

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
network-specific hardware acceleration. Current raw results and qualification
state are retained in `logs/sel4-network-20261121`; physical performance is
pending.
