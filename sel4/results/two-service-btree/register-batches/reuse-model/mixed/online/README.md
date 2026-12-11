# Binding after observing repeated calls

## Prediction before measurement

The client receives one destination at a time and pays for a hardware binding when it sees the eighth consecutive call to the same worker. The first seven calls use ordinary IPC. It releases an active binding when the destination changes or the sequence ends. Compare this rule with always using IPC, always binding, and a caller that knows the remaining visit length and binds at the beginning of visits of at least eight calls.

Use the previous eight visits of 2, 16, 4, 12, 16, 2, 12 and 4 calls, then test 1, 1, 1, 31, 31, 1, 1 and 1. Both sequences alternate workers, give each worker 34 calls, and perform 272 lookups in 68 four-key calls. The second concentrates work in two long visits. The schedules are deliberately constructed. This tests decisions with future destinations hidden from the online rule and does not simulate arrival delays.

With the previously calibrated 7,801 cycles per binding and 1,107 cycles saved per protected call, the online rule predicts 208 extra cycles versus ordinary IPC on the original schedule (28 protected calls, four bindings), effectively a tie. On the concentrated schedule it predicts 37,534 fewer cycles (48 protected calls, two bindings). Always binding predicts 12,868 fewer cycles than IPC on either schedule. We therefore expect the online rule to lose to always binding in the first schedule and beat both fixed routes in the second. We expect the rule with known lengths to win in both. Assess each policy within the same guest, in opposite pass orders, on three FPGA boots. [Prior measurements](../README.md)
