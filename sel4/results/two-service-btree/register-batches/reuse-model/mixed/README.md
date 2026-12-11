# Choosing a transport for queued work at two index services

## Prediction before the FPGA run

One client visits two live services in alternation. The ready queue lengths in service calls are 2, 16, 4, 12, 16, 2, 12 and 4. Each call carries four keys, giving 68 calls and 272 verified lookups. Both workers receive one visit of each length. The caller knows each visit's queue length before dispatch. It never reorders requests. Compare ordinary IPC on every visit, protected RPC on every visit, and protected RPC only for visits with at least eight calls. Every protected visit pays for binding and unbinding inside timing. Run all policies in forward and reverse policy order on three boots of one guest.

The prior four-key calibration estimated 7,801 cycles per binding and 1,107 cycles saved per protected call. It predicts that selective binding (four bindings, 56 protected calls) costs 30,788 fewer cycles than ordinary IPC, while always binding (eight bindings, 68 protected calls) saves 12,868 cycles. The predicted ordering is selective, always protected, always IPC. Compare within the same boot and pass. The queue lengths are a constructed test of the earlier threshold. They do not estimate how often applications encounter this pattern. [Prior calibration](../README.md)

## FPGA results

Selective binding was fastest in both pass orders on all three boots. It saved 14.4% of cycles versus always using ordinary IPC (range 13.6–15.4%) and 9.8% versus always binding (7.2–12.5%). These percentages are medians of six within-pass reductions. Always binding also beat ordinary IPC in every pass. The measured median savings over IPC were 25,564 cycles for selective binding and 9,068 for always binding, below the predicted 30,788 and 12,868. The forecast got the ordering right while overestimating the savings. All 4,896 timed key lookups returned the expected worker-specific values.

The workload times decisions, all calls, and binding changes, after both services have started and warmed their indexes. Each visit runs to completion and releases any binding. An application that cannot see the queue length at dispatch, or can keep a binding across intervening visits, faces a different decision. The threshold of eight was fixed in advance using this index service and message size. [Prediction committed before measurement](https://github.com/connoryang1/zynq-parrot/blob/0a919c1d4/sel4/results/two-service-btree/register-batches/reuse-model/mixed/README.md) · [Cycle counts](cycles.csv) · [Board and guest hashes](board.log)

Apply guest.patch on top of the two-service register-batches guest (before the uniform-reuse guest patch). Use the same two-service worker. This guest used ASID reuse, local fences, budget zero and retargeting off. Run `python3 compare.py mix?.log` in this directory to check the routing counts and reproduce cycles.csv.
