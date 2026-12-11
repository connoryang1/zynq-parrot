# Live UDP echo through the seL4 service on BlackParrot

The VM sends a complete IPv4/UDP request in an outer UDP datagram across the board's Ethernet link. ARM Linux removes the run identifier and passes the inner bytes over BlackParrot's existing console input. Inside seL4, the client places them on the shared packet page and calls the isolated lwIP worker. ARM forwards the guest's reply to the VM. The VM checks the addresses, ports, checksums, sequence-dependent payload and successive reply identifiers. The ARM relay itself performs no echo processing. [ARM bridge](live_bridge.py) · [VM client](live_client.py)

Each boot exercises four 64-byte payloads in the order ordinary IPC, protected RPC, protected RPC, ordinary IPC. The guest checks the chosen call path and service counter. Each client record includes the exact packet bytes and its VM send-to-receive time. The console moves two ASCII hex characters per byte in each direction. Printing the reply, bridge scheduling, ARM Linux and the management network all fall within the host's timing interval. Four calls per boot exercise functionality. A throughput or tail-latency comparison needs a different data path and a longer run.

Eight live requests passed across two independent FPGA boots, four per transport. [First VM record](live-1.tsv) · [First guest transcript extract](guest-1.txt) · [Second VM record](live-2.tsv) · [Second guest transcript extract](guest-2.txt)

The earlier input check queued four fixed packets on the ARM side before starting the guest. The VM independently validated the resulting guest packet bytes after the run. [Fixed input and replies](prefed.tsv)

## Reproduction

1. Start with the fixed-entry seL4 network guest and R3 FPGA package used in the [in-memory comparison](../../README.md). In a private materialized checkout, make private copies of any symlinked source files touched by the [guest patch](guest.patch). Apply it at the checkout root with `patch -p1 < guest.patch`, build the guest and package the NBF. The patch delegates the console input frame to the test client and preserves the lwIP worker. The tested guest image SHA-256 is `1ba3e7b5efa30d963541de1efe61a3905b21828558dffc426d1894fed3e4dd6a`.
2. From this directory build the validator with `sh ../lwip/build.sh "$(git rev-parse --show-toplevel)" /tmp/rpc-host-lwip.so`. Run `python3 run.py OUT PACKAGE BIT_SHA GUEST_NBF /tmp/rpc-host-lwip.so SERIAL_RUNNER`. Supply the existing foreground PYNQ serial launcher for the last argument. The launcher retains its firmware and image checks. The board runner holds the shared FPGA reservation for power cycling, staging, execution and verification. VM replies and timestamps are in `OUT/client.log`, and the guest transcript is in `OUT/<guest-name>.log`.
3. Replay a saved packet record with `python3 verify.py /tmp/rpc-host-lwip.so live-1.tsv`. The verifier expects four complete request/reply pairs with ascending reply identifiers.
