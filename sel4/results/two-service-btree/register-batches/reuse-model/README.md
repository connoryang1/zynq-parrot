# Predicting when two-service protected RPC pays for binding

**Ordinary IPC won at six calls per binding, seven was close, and protected RPC won at eight and nine.** This held for both one- and four-key messages. At seven, protected RPC won four of six pairs at each message width. The frozen model predicted the median winner for seven of eight schedules, missing the one-key case at seven calls. Each schedule used three guest boots and both pass orders on one FPGA.

## Model and calibration

For a fixed key stream and message width, approximate the difference between protected and ordinary IPC cycles as

```
extra protected cycles = bindings × net cost per binding − calls × saving per call
```

The binding term includes any difference in locality or control flow when the caller moves between workers. The fitted value is an effective cost. These application timings combine descriptor installation with the other costs of changing workers.

The calibration uses the four-key and 32-key worker visits in the earlier guest. Each sequence covers 64 keys and therefore has 16 or two bindings, respectively. For each boot, pass direction and message width, we fit the two parameters to these two observations. The median net cost was 7,840 cycles per binding with one key per call and 7,801 with four. The corresponding fitted savings were 1,074 and 1,107 cycles per call. Testing against the 8- and 16-key visits from the same passes gave the correct winner in all 24 intermediate comparisons. Absolute prediction error for the cycle difference, divided by ordinary IPC cycles, was 1.9% at the median and 6.0% at the maximum. [Calibration data](../comparison.csv) · [Interpolation errors](interpolation.csv)

## Forecast and new workload

Before testing a second guest, we committed the predicted total cycle difference and winner for each of eight schedules. Each sequence visits two pre-existing workers in alternation and charges eight complete binding lifetimes. Each visit sends six, seven, eight or nine calls carrying either one or four keys. The caller cycles through the original sequence of 64 keys, preserves their order, and checks every returned value against the intended worker. Longer runs revisit keys. This changes both the number of keys processed and the worker access pattern relative to calibration. [Frozen predictions](https://github.com/connoryang1/zynq-parrot/blob/d0a4ef01b/sel4/results/two-service-btree/register-batches/reuse-model/forecast.csv) · [New guest schedule](guest.patch)

| Keys per call | Calls per binding | Forecast extra protected cycles | Measured extra protected cycles, median | Protected / IPC throughput | Protected wins |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 6 | +10,919 | +14,977 | 0.870× | 0/6 |
| 1 | 7 | +2,276 | -1,892 | 1.016× | 4/6 |
| 1 | 8 | -6,367 | -7,706 | 1.061× | 6/6 |
| 1 | 9 | -15,010 | -14,516 | 1.108× | 6/6 |
| 4 | 6 | +8,559 | +8,925 | 0.939× | 0/6 |
| 4 | 7 | -444 | -222 | 1.001× | 4/6 |
| 4 | 8 | -9,446 | -9,178 | 1.056× | 6/6 |
| 4 | 9 | -18,448 | -18,740 | 1.106× | 6/6 |

Positive cycle differences favor ordinary IPC. At eight calls per binding, protected RPC delivered 6.1% and 5.6% higher median throughput for one and four keys per call. The seven-call results were sensitive to run variation. The tested conditions support a crossover region for these two warmed B+trees, with no established universal threshold for other services.

Run `python3 fit.py` to regenerate the forecasts, `python3 check.py reuse?.log` to reproduce the [paired measurements](measured.csv), and `python3 compare.py` to reproduce the [validation table](validation.csv). [Board and guest hashes](board.log) · [First boot](reuse1.log) · [Second boot](reuse2.log) · [Third boot](reuse3.log)

## What did a wrong transport choice cost?

Score the pre-run forecasts for the index and [packet service](../../../network-packet-costs/bursts/reuse/crossover/README.md) by charging the measured cycles of the transport they selected. As a hindsight reference, charge the lower of the two observed times for each paired comparison. Sum the cycles for all the tested schedules on each boot.

| Fixed workload mix | Extra cycles over hindsight, boot range | Cycles saved over always using ordinary IPC | Cycles saved over always using protected RPC |
|---|---:|---:|---:|
| B+tree | 0.14–0.17% | 4.00–4.49% | 1.70–2.07% |
| UDP | 0.00–0.02% | 0.16–0.19% | 0.32–0.34% |

For the index, the forecast missed two of sixteen paired choices per boot. The worst individual miss cost 2.41%. For UDP it missed two of twelve choices across the three boots, and the worst cost 0.07%. On these UDP schedules the scope for improvement over always using ordinary IPC was small even with accurate predictions.

This calculation scores choices using previously timed complete runs. It assumes the number of calls per binding is known and charges no cost for discovering it or selecting the transport. The workload mix follows the experiment’s schedule counts and carries no production frequency weighting. Run `python3 decision-cost.py` to reproduce the [paired totals](decision-cost.csv).
