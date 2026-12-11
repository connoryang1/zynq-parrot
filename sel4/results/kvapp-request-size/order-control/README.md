# Does measuring ordinary IPC first change the B+tree result?

This guest brackets two scalar checked-word passes with two four-key ordinary IPC passes on the same live service. All four passes repeat the same stream. Each includes eight warmup requests and 64 timed requests, comprising 288 timed key lookups. The timer includes parsing, service calls and formatting the response. The application validates the complete stream checksum against its direct control. Binding and unbinding occur outside the timed loops. Both protected passes reuse one binding.

Compare the first IPC pass with the first protected pass, and the last IPC pass with the last protected pass. Report the ratio of summed IPC cycles to summed protected cycles as the per-boot estimate. This design checks sensitivity to a fixed backend order. It still uses a single deterministic stream, a warmed service and one board.

The [guest change](guest.patch) applies to revision b55d61971 and uses the same r3 bitstream as the earlier request-size measurements. The queued NBF has SHA-256 7e2b2a0fee60c7d546da88bdd3f1e6dafb012e2f48a52eab9de24197fd50da21. A physical result requires a passing board boot. Run the [paired checker](../compare_order.py) on the board runner's complete transcript.
