# How UDP payload size changes protected RPC savings

Both transports build one IPv4/UDP request, send the server a descriptor for the same mapped packet page, call the same lwIP echo handler and verify the reply. A larger payload increases the packet work even though the call still carries four words. The caller and server read the same cycle counter around each stage. [Caller](../../sel4test/sel4_rpc_network_test.c) · [Service](../../sel4test/sel4_rpc_network_service.c)

| UDP payload | Ordinary IPC cycles/packet | Protected cycles/packet | Total saved | Saved entering and returning | Saved inside handler | Saved building and checking |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 64 B | 8,847 | 6,401 | 2,446 | 1,938 | 419 | 89 |
| 512 B | 28,589 | 26,194 | 2,394 | 1,932 | 540 | −77 |
| 1,400 B | 67,616 | 65,171 | 2,445 | 891 | 870 | 684 |

These are mean cycle differences across three boots, rounded independently. Each boot contributes 64 recurring packets per path and payload. The first packet of every sequence and binding costs are excluded. The handler interval includes badge and buffer checks as well as lwIP processing. Entering and returning includes runtime and dispatch work. The timing boundaries do not distinguish architectural handoff latency from software or cache effects.

Every payload saved about 2,400 cycles per recurring packet. Ordinary processing cost grew from 8,847 to 67,616 cycles, so the same absolute saving made a smaller percentage difference. The distribution also changed. At 64 bytes about 79% of the observed gain fell between the caller and handler timestamps, compared with 36% at 1,400 bytes. This limits how much of the total can be attributed to faster entry and return. NIC, driver and wire activity were outside the experiment.

[Per-boot cycle sums](cycles.csv) · [Reproduction script](../../../scripts/sel4/network_packet_costs.py) · [Batch results including binding](../sel4-network-fixed-fpga-summary.json). Pass the three sel4-network-fixed-fpga-trial logs to the script in trial order to reproduce the table inputs.

A [matched packet-batching experiment](bursts/README.md) compares 1, 4 and 16 ready packets per service call, including binding and unbinding after 32 packets.
