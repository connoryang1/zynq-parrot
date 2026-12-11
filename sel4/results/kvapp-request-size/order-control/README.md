# Does measuring ordinary IPC first change the B+tree result?

This guest brackets two scalar checked-word passes with two four-key ordinary IPC passes on the same live service. All four passes repeat the same stream. Each includes eight warmup requests and 64 timed requests, comprising 288 timed key lookups. The timer includes parsing, service calls and formatting the response. The application validates the complete stream checksum against its direct control. Binding and unbinding occur outside the timed loops. Both protected passes reuse one binding.

Compare the first IPC pass with the first protected pass, and the last IPC pass with the last protected pass. Report the ratio of summed IPC cycles to summed protected cycles as the per-boot estimate. This design checks sensitivity to a fixed backend order. It still uses a single deterministic stream, a warmed service and one board.

The [guest change](guest.patch) applies to revision b55d61971 and uses the same r3 bitstream as the earlier request-size measurements. The guest NBF has SHA-256 7e2b2a0fee60c7d546da88bdd3f1e6dafb012e2f48a52eab9de24197fd50da21. Run the [paired checker](../compare_order.py) on the board runner's complete transcript.

## Physical result

The [first order-controlled boot](boot1.log) passed the entire guest suite. Both IPC passes and both protected passes matched the direct checksum for all 324 lookups including warmup.

| Four-key IPC before | Scalar protected, first | Scalar protected, second | Four-key IPC after |
| ---: | ---: | ---: | ---: |
| 365,333 cycles | 331,633 cycles | 335,770 cycles | 364,870 cycles |

Scalar checked RPC was 1.102× faster in the first adjacent comparison and 1.087× faster in the reverse comparison. Summing both passes per path gives 1.094×, close to the earlier three-boot median of 1.095×. The change in execution order preserved the advantage on this boot. The two comparisons share one board boot and one tree. They provide one order-controlled observation.
