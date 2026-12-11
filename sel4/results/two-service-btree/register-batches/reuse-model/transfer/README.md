# Does an eight-call binding rule transfer?

At exactly eight calls per binding, the protected path won on every UDP boot and ordinary IPC won on every shared-page index pass. A threshold from the two-worker index therefore gives opposite advice to the measured result for one of these two services. All workers were already running. Each comparison charges for binding the worker and completing the same requests on each transport.

| Workload | Intermediate comparisons | Correct route using eight calls | Correct route using a local two-point fit | Largest local prediction error as % of IPC cycles |
|---|---:|---:|---:|---:|
| Shared-page index | 48 | 42 | 48 | 1.52% |
| UDP echo, 16 packets per call | 3 | 3 | 3 | 0.38% |

The eight-call rule uses protected RPC when the total call count divided by all charged bindings is at least eight. This compares complete periodic schedules, including any final partial visit. The [earlier two-worker experiment](../README.md) supplied that threshold. For the local fit, take the two observed schedules with the fewest and most bindings in each boot/pass, holding the number of calls fixed. Fit the measured protected-minus-IPC cycles to (binding count × cost per binding) − (call count × saving per call). Use those coefficients to predict the remaining schedule(s) in the same run. Positive predicted differences select IPC. The median fitted cost/saving ratio was 8.70 calls for the index and 5.70 for UDP. The UDP experiment sampled only one interior schedule, eight calls per binding, so it gives little resolution near its fitted crossover.

The [index data](../../../../kvapp-request-size/four-key-copied/register-ipc/shared-page/matched/renewal/README.md) covered 64 requests per pass with one round trip per request. Its two calibration schedules charged one and 64 renewals. The [UDP data](../../../../network-packet-costs/bursts/reuse/README.md) pooled two passes of 16 calls each per transport on every boot. Its calibration schedules charged two and 16 bindings. The six index comparisons at each schedule are two passes on each of three boots. Repeated passes share hardware and inputs. All measurements predate this analysis. The local fits test interpolation with separate calibration for each run. Validation on a new deployment would need independent calibration and measurement runs.

Run `python3 analyze.py` for the [row-level comparisons](comparisons.csv). Each source experiment also supplies a verifier for its raw FPGA logs.
