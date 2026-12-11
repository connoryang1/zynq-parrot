# Running the benchmark's lwIP echo through the board Ethernet link

A client in the build VM sent complete IPv4/UDP requests inside ordinary UDP datagrams to ARM Linux on the PYNQ. The ARM relay passed each inner packet to the same compiled lwIP workload source used by the seL4 guest. It returned the resulting IPv4 reply over the management network. The VM checked both inner checksums, addresses, ports, sequence-dependent payload and advancing IPv4 reply identifier. Echoing the incoming outer bytes would fail verification.

| Inner payload | Verified measured requests | Median round-trip time |
| ---: | ---: | ---: |
| 64 B | 192 | 2.174 ms |
| 512 B | 192 | 2.289 ms |
| 1,400 B | 192 | 2.523 ms |

The client kept one request outstanding. Each of three rounds rotated the size order, warmed up with eight packets per size and measured 64 more. All 648 transactions passed, including 72 warmups. The table gives the median of the three round medians. Host timing spans sending the outer datagram through receiving its reply. It includes the VM, routed link, ARM Linux stack, Python relay and native ARM lwIP. The independent VM-side verification follows the ending timestamp. The ARM build used GCC 7 on armv7l. [Round medians](summary.csv) · [Recorded RTTs](rtt.csv) · [Source of the shared packet operation](../../../../workloads/lwip_udp/workload.c)

Run `bash run.sh user@board-address > rtt.csv` from this directory under the shared board reservation. This uses an ephemeral port, builds temporary native binaries for the VM and ARM, and removes the temporary board directory on exit. Run `python3 summary.py` to verify the sample order and regenerate the table.

The Ethernet controller and both UDP socket endpoints in this control are outside BlackParrot. It establishes that the inner packet format and validator work across the physical link. An integrated guest measurement also needs a live channel that transfers each packet into seL4 and returns the service's actual reply. The [existing board loader](../../../../../cosim/include/common/bsg_host.h) can transfer console bytes, while the current guest uses prebuilt requests and the foreground loader runs with empty stdin. The additional host/guest transfer and its queueing would be part of an integrated timing.
