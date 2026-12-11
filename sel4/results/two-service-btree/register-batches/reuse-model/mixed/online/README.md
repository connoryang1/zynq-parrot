# Binding after observing repeated calls

## Prediction before measurement

The client receives one destination at a time and pays for a hardware binding when it sees the eighth consecutive call to the same worker. The first seven calls use ordinary IPC. It releases an active binding when the destination changes or the sequence ends. Compare this rule with always using IPC, always binding, and a caller that knows the remaining visit length and binds at the beginning of visits of at least eight calls.

Use the previous eight visits of 2, 16, 4, 12, 16, 2, 12 and 4 calls, then test 1, 1, 1, 31, 31, 1, 1 and 1. Both sequences alternate workers, give each worker 34 calls, and perform 272 lookups in 68 four-key calls. The second concentrates work in two long visits. The schedules are deliberately constructed. This tests decisions with future destinations hidden from the online rule and does not simulate arrival delays.

With the previously calibrated 7,801 cycles per binding and 1,107 cycles saved per protected call, the online rule predicts 208 extra cycles versus ordinary IPC on the original schedule (28 protected calls, four bindings), effectively a tie. On the concentrated schedule it predicts 37,534 fewer cycles (48 protected calls, two bindings). Always binding predicts 12,868 fewer cycles than IPC on either schedule. We therefore expect the online rule to lose to always binding in the first schedule and beat both fixed routes in the second. We expect the rule with known lengths to win in both. Assess each policy within the same guest, in opposite pass orders, on three FPGA boots. [Prior measurements](../README.md)

## FPGA results

| Visit pattern | Online cycles relative to ordinary IPC | Online cycles relative to always binding |
|---|---:|---:|
| Several medium visits | 4.5% more (2.9–5.6%) | 11.5% more (8.4–15.1%) |
| Two long visits | 18.2% fewer (16.5–19.2%) | 11.4% fewer (9.5–13.7%) |

Each entry is the median within-pass difference across six comparisons, with the full range in parentheses. With the same total calls and number of worker changes, the online decision lost to both fixed policies in every medium-visit pass and beat both in every long-visit pass. Waiting seven calls before binding left 28 protected calls over four bindings in the medium case, versus 48 over two bindings in the long case. Knowing the lengths in advance was fastest in every pass.

The forecast correctly ranked the online rule against always binding for both patterns. It predicted approximate parity with ordinary IPC for the medium case, where the measured median loss was 8,153 cycles. For the concentrated case it predicted a saving of 37,534 cycles versus IPC and measured 31,872. These are total execution times for the compiled policies. They include routing decisions, locality effects and the worker checks. All 13,056 timed key lookups passed.

The guest precomputes each request's destination before timing. Only the known-length policy consults the array of remaining calls. The online decision reads the current destination and its consecutive-call count. It binds at call eight and unbinds on the next destination change or at sequence end. The core issues the next call immediately after receiving the previous reply. Real interarrival delays, concurrent arrivals and alternative predictions of reuse remain unmeasured.

Apply guest.patch to the parent mixed-queue guest with the same configuration. Run `python3 compare.py onl?.log` to reproduce cycles.csv. [Frozen prediction](https://github.com/connoryang1/zynq-parrot/blob/d08fa7692/sel4/results/two-service-btree/register-batches/reuse-model/mixed/online/README.md) · [Timing and route counts](cycles.csv) · [Board and guest hashes](board.log)

## How much can it cost to obtain a queue length?

The known-length policy reads a precomputed length at the start of each visit. Its running time includes reading that length and making the binding decision. A deployment that has to obtain the length separately can spend only the cycles it saves over another policy. For each timed pass, take the lowest cycle count among ordinary IPC, unconditional binding and the eighth-call rule. Subtract the known-length time and divide by the eight visits. Assuming the request order and all other costs stay fixed, this is the additional average cost per visit at which the measured advantage disappears.

| Visit schedule | Fastest measured alternative on every pass | Additional cycles per visit at break-even, median [range] |
| --- | --- | ---: |
| Several medium visits | Bind at every visit | 2,012 [1,307–2,393] |
| Two long visits and six single calls | Bind on the eighth consecutive call | 2,142 [1,905–2,399] |

The bounds compare measured policies. They do not establish the cost of querying a real queue, waiting for future requests, or displacing another runnable thread. Run compare.py with --decision-cost and the three onl logs to reproduce the [paired differences](decision-cost.csv).
