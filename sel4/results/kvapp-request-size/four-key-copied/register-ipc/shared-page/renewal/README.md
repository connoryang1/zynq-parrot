# Binding lifetime against shared-memory IPC

Six measurements across three FPGA guest boots put sixteen B+tree requests per binding close to parity with the fastest tested ordinary IPC design. Protected RPC won every comparison at sixteen, but only by 0.9–1.6% in speedup. At eight requests it lost every comparison. At 32 requests its median speedup was 1.078×.

| Requests per binding | Median ordinary IPC cycles / protected cycles | Range |
| --- | ---: | ---: |
| No renewals | 1.174× | 1.172–1.180 |
| 64 | 1.115× | 1.110–1.120 |
| 32 | 1.078× | 1.077–1.082 |
| 16 | 1.010× | 1.009–1.016 |
| 8 | 0.912× | 0.910–0.914 |
| 4 | 0.759× | 0.757–0.766 |
| 1 | 0.383× | 0.383–0.386 |

Each pass timed the same 64 text requests, covering 288 lookups. Ordinary seL4 IPC completed each request in one round trip, using registers for up to four keys and a shared page for larger requests. The protected client sent up to four keys per call. Its renewal sweep included kernel unbind and rebind of the same warm worker beginning at the first timed request. Each boot ran the seven intervals forward and backward. The numerator is the mean of its two same-boot ordinary shared-page IPC passes. All guest checks and both run orders passed on a single board. Intervals between eight and sixteen and the cost of worker replacement were not measured.

Without the renewal-counting wrapper, the same boots measured 1.190–1.196× with a live binding. The no-renewal row above includes the wrapper and ran later in the guest. The earlier [register-only control](../../renewal) gave a larger margin at eight requests.

Build the [shared-page guest](../README.md), then apply the [existing renewal patch](../../renewal/renewal.patch). Run scripts/sel4/summarize_kv_lease.py with --shared-page and each transcript to reproduce the [42 paired observations](comparison.csv). Run the parent directory's compare.py on all three transcripts to validate the ordered controls. [Board and image identities](board.log) · [Boot 1](hybrid1.log) · [Boot 2](hybrid2.log) · [Boot 3](hybrid3.log)
