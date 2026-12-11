# Two seL4 clients sharing one B+tree service

With explicit message registers on both the ordinary client and server, the median throughput advantage was **10.6%** (8.4–11.1%). [Faster ordinary server and paired data](register-server/README.md)

With the original ordinary server, across three FPGA guest boots, protected RPC delivered **13.9% higher aggregate lookup throughput** at the median (13.7%, 13.9%, 15.1%). All 768 replies matched the expected value. The two clients yielded after every lookup on both paths, so the measurements include an ordinary seL4 scheduling call per lookup. [Per-boot cycle counts](throughput.csv)

Two client processes on one BlackParrot core each issue 32 synchronous GETs to one server. Each client uses its own badged endpoint capability and visits the same sequence of keys on every pass. Both check the found flag and value on every reply and yield after each lookup. Yield gives the scheduler a chance to run the other client. A separate guest recorded the order in which clients started their lookups. [Observed alternation](register-server/client-order/README.md)

Each boot runs four passes over the warm tree in IPC, protected RPC, protected RPC, IPC order. Software uses seL4_CallWithMRs and the ordinary service dispatcher. Protected RPC uses the generic checked interface to the scalar service and verifies that every call completed on the hardware path. The owner binds and the peer joins before timing. The timer starts before the owner releases the peer and stops after both lookup loops finish and the owner receives the peer's completion message. Worker creation, binding and teardown are outside the timed interval.

The ratio of the summed ordinary cycles to the summed protected cycles measures aggregate throughput across both clients, including scheduling and synchronization. Each transport completes 128 lookups per boot. The benchmark measures one key per call and does not estimate per-client tail latency.

Apply guest.patch to revision 996c2ebb1 and build the seL4 guest with KernelBlackParrotRpcRetarget enabled and KernelBlackParrotRpcBudgetUnits set to 255. The analyzer requires four complete, verified phases and a passing guest and runner for every supplied log.
