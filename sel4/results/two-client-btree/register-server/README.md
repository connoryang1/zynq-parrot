# Two-client B+tree with explicit seL4 message registers on both ends

Protected RPC delivered 10.6% higher aggregate lookup throughput at the median across three FPGA boots (8.4–11.1%). Both clients yielded after every lookup, and all 768 replies passed their checks. The ordinary IPC path used a median 4,256 cycles per completed lookup, compared with 4,365 on the earlier image. This corresponds to 2.5% fewer ordinary IPC cycles across the two build medians. The 10.6% throughput result pairs the two transports within each new boot.

Only the ordinary server loop changed in source. It receives and replies with seL4's explicit message-register interfaces, and passes the received badge and request through the existing dispatcher. Both paths retain the same caller checks and B+tree operation. Binding and worker creation are outside timing. Build layout and boot variation can affect both paths across images, so the change from 13.9% to 10.6% cannot all be attributed to register handling.

Apply the parent guest.patch and then register-server.patch to commit 996c2ebb1. Use the parent build configuration and run its summarize.py on reg1.log through reg3.log. [Measured cycles](throughput.csv) · [Board record](board.log) · [Earlier comparison and workload](../README.md)

A separate traced guest found that successive GETs came from different clients roughly 97% of the time on either transport. Its instrumented timings varied in which transport won. [Trace results and limitations](client-order/README.md)

An uninstrumented repeat that ran both phase orders gave 8.9% higher combined throughput across three boots. [Repeated original image and order comparison](repeat/README.md)
