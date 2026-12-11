# Keeping one index worker bound during calls to a second worker

The hardware binding remained usable across ordinary IPC to the other worker. Holding worker 1 (478 of 768 requests) took 2.7% more cycles than ordinary IPC across the three windows, compared with 45.3% more for worker 0 (290 requests). Worker 1 won in the middle window in all six passes, saving 2.4% at the median with 169 of 256 calls. Frequent consecutive calls to one worker therefore are only one way to recover binding cost. A binding can also pay for itself across intervening calls if the selected worker handles enough traffic.

| Requests to bound worker / 256 | Window | Worker | Median change in cycles vs ordinary IPC |
|---:|---|---:|---:|
| 105 | First | 0 | +41.0% |
| 151 | First | 1 | +7.8% |
| 87 | Middle | 0 | +52.0% |
| 169 | Middle | 1 | −2.4% |
| 98 | Last | 0 | +42.8% |
| 158 | Last | 1 | +2.9% |

For each boot and pass, sum the three window cycle totals for each policy before calculating the combined percentage. Across six paired comparisons the ranges were +2.6–3.2% for worker 1 and +44.6–45.4% for worker 0. All 13,824 timed replies matched their expected worker and value. The successful forced-hardware calls verify that the binding survived ordinary IPC to a different address space. These traffic shares describe the measured windows; they do not establish a universal break-even fraction. [Cycles and counts](cycles.csv) · [Board and image hashes](board.log)

Each policy serves the same 256 requests in each of the three trace windows. Ordinary IPC sends every lookup through seL4. The other two policies bind worker 0 or worker 1 before the first lookup, use protected RPC for every lookup to that worker, and use ordinary IPC for every lookup to the other worker. The timed interval includes the initial bind, every lookup and the final unbind. Each window starts without a binding. Worker selection is fixed for the window, requires no knowledge of future requests and is reported for both possible choices.

This guest enables descriptor retargeting so that the caller can use its binding again after executing unrelated IPC. It also enables the 65,280-cycle execution budget. All three policies run on the same kernel. The previous trace guest disabled these options, so compare each policy with the ordinary IPC control in its own build. The kernel parks the descriptor when an ineligible thread is scheduled and restores its authorized caller on return. This core has two hardware address-space identifiers. Binding pins both, so the third address space can borrow one and trigger translation flushes. The guest measures the total cost of these paths. [Kernel return path](../../../../../../platform/blackparrot/kernel/rpc.c) · [Address-space switching](../../../../../../platform/blackparrot/kernel/ipcvariant.c)

Apply guest.patch to the parent trace guest and reuse its trace_requests.h. Set KernelBlackParrotRpcRetarget=ON and KernelBlackParrotRpcBudgetUnits=255, retaining the parent's ASID reuse, local fences and ordinary IPC fastpath. Run `python3 compare.py pin?.log` here to check call counts against the replay header and regenerate cycles.csv. [Trace provenance and workload limitations](../README.md)

## Can the previous window predict a sustained concentration of calls?

The middle FPGA window is the one in which pinning helped. Worker 1 served 169 of its 256 requests. We used that observed share as a reference and asked how often a dispatcher could recognize a similarly concentrated window in advance. For each hash seed, we divided the second half of the million-request trace into 1,953 successive windows of 256, leaving 32 trailing requests out. Before each window the dispatcher could see the previous 256 destinations. It selected a worker only if at least 169 of those requests went to it. Each prediction was scored against the following window, including predictions that failed.

| Hash seed | Windows where either worker reached 169 | Predictions made | Selected worker reached 169 again |
| --- | ---: | ---: | ---: |
| 0 (FPGA assignment) | 194 / 1,953 | 194 | 27 / 194 (13.9%) |
| 1 | 66 / 1,953 | 66 | 5 / 66 (7.6%) |
| 2 | 28 / 1,953 | 28 | 2 / 28 (7.1%) |

Restricting the choice to the more frequent worker from the first 500,000 requests produced the same number of successes at each seed. On the FPGA assignment, high concentration was somewhat more likely after a concentrated window (13.9%) than in an arbitrary window (9.9%), but most predictions still missed. The reference of 169 was chosen retrospectively from the middle FPGA window. This analysis measures worker traffic share on the projected destinations. It supplies neither a cycle prediction for unmeasured windows nor a minimum profitable share. Reproduce the [counts](placement.csv) by passing `--placement placement.csv` to [project.py](../project.py) with the pinned trace input.
