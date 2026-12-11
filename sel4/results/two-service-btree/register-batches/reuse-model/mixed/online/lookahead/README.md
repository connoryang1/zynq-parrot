# Choosing a binding from queued destinations

The earlier experiment gave the short-call dispatcher a precomputed visit length. Here it receives an already populated array of destinations and reads ahead until it finds eight consecutive calls to the same worker, reaches a different worker or runs out of work. All reads used for this decision fall inside the timed interval. The queue is local to one dispatcher and all requests are already available.

For each of the two existing eight-visit schedules, measure every one of the 256 choices of which visits use protected RPC. A visit uses one transport from start to finish and relinquishes its binding at the next destination. Also run the eight-call threshold using stored lengths and using the queue scan. The test returns to ordinary IPC between protected visits. Each phase checks the results of 272 key lookups. Each boot runs every phase twice in opposite orders.

Before timing, choose the fastest fixed assignment by the sum of its two passes on the first boot. Evaluate that assignment on boots two and three without reselection. Compare the queue scan with ordinary IPC, the stored-length threshold and the assignment selected on boot one. The selected assignment knows the entire schedule in advance. It provides an empirical benchmark for this visit-level choice. The comparison excludes time spent accumulating requests and communicating with queue producers.

## FPGA results

On both schedules, the threshold selected the same visits as the fastest of the 256 fixed assignments on boot one. That same assignment was fastest among the 256 again on each held-out boot. On the medium schedule it bound on visits of 16, 12, 16 and 12 calls. On the concentrated schedule it bound on the two visits of 31 calls.

| Schedule | Queue scan versus ordinary IPC, boots 2 and 3 | Queue scan versus boot-one plan, boots 2 and 3 |
|---|---|---|
| Several medium visits | 13.41% and 14.40% fewer cycles | 1.36% more and 0.32% fewer |
| Two long visits | 27.41% and 27.26% fewer cycles | 0.79% fewer and 0.33% more |

Each comparison sums the forward and reverse passes within a boot. A scan and a fixed plan can make identical binding decisions and still take different numbers of cycles. The compiler emits separate paths for the scan and the fixed plan. In the linked caller the scan checks the current destination and up to seven more with individual loads at offsets 4 through 28 bytes. Its timing includes those reads, the control flow, calls and release. The experiment measures the complete policies. It cannot isolate the cycle cost of a single queue read.

All 3,096 timed phases checked 272 lookups each. Each boot used the same R3 FPGA bitstream and guest image (NBF SHA-256 `23afc1c179d836e7e2dbc1c0a5a6d47c7e59d41db64d429fd60f2f97b30736fc`). The fixed plans choose freely among the eight visits but hold one route for an entire visit. The two test schedules and two distinct worker indexes were fixed across boots. These results measure repeatability and the costs of decisions on those schedules. [Per-boot cycles and selection](cycles.csv) · [Protocol recorded before timing](https://github.com/connoryang1/zynq-parrot/blob/24deb521b6c0c5da7d301bc4bf6b6377818a5fd2/sel4/results/two-service-btree/register-batches/reuse-model/mixed/online/lookahead/README.md)

Apply guest.patch to the materialized parent online guest. Run `python3 compare.py boot1.log.gz boot2.log.gz boot3.log.gz` here to regenerate cycles.csv. The checker validates phase order, binding and call counts against each scheduled visit, and guest and runner verdicts.
