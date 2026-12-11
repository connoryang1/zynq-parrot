# Choosing a transport for queued work at two index services

## Prediction before the FPGA run

One client visits two live services in alternation. The ready queue lengths in service calls are 2, 16, 4, 12, 16, 2, 12 and 4. Each call carries four keys, giving 68 calls and 272 verified lookups. Both workers receive one visit of each length. The caller knows each visit's queue length before dispatch. It never reorders requests. Compare ordinary IPC on every visit, protected RPC on every visit, and protected RPC only for visits with at least eight calls. Every protected visit pays for binding and unbinding inside timing. Run all policies in forward and reverse policy order on three boots of one guest.

The prior four-key calibration estimated 7,801 cycles per binding and 1,107 cycles saved per protected call. It predicts that selective binding (four bindings, 56 protected calls) costs 30,788 fewer cycles than ordinary IPC, while always binding (eight bindings, 68 protected calls) saves 12,868 cycles. The predicted ordering is selective, always protected, always IPC. Compare within the same boot and pass. The queue lengths are a constructed test of the earlier threshold. They do not estimate how often applications encounter this pattern. [Prior calibration](../README.md)
