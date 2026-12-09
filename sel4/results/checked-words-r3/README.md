This PYNQ-Z2 run evaluates the checked four-word stub on the same seL4 guest and service bodies as ordinary endpoint IPC, generic protected RPC, and the in-process control. It records a separate first checked call and 64 subsequent timed calls per workload. The measurements use the core-wide cycle counter.

The r3 bitstream and guest image fingerprints are in `board.log`. The guest is from `6a2cf13c9` with budget 255, RETARGET, ASID reuse, local fences and the release IPC fastpath. The guest verified both operand-order cases, 32 protected calls by each of two clients, and mapping and capability lifecycle checks. Its three-test suite completed with CORE PASS, BSG PASS and runner status 0. This guest uses the existing two-client bootstrap with a server-TCB capability. Endpoint-only JOIN has a distinct test image.

| Service | Ordinary IPC median | Generic protected median | Checked first | Checked median | Checked p95 | Checked max |
|---|---:|---:|---:|---:|---:|---:|
| Null | 1799 | 548 | 1594 | 427 | 427 | 2845 |
| KV lookup | 2067 | 736 | 892 | 598 | 660 | 3015 |
| Flat B-tree lookup | 2136 | 820 | 1252 | 770 | 834 | 868 |

The scalar checked stub cut median latency by 22.1%, 18.8%, and 6.1% against the generic protected path on these three short calls. The longer compute4096 case took 35525 checked cycles versus 35667 generic protected and 36785 ordinary IPC cycles. All eight first and tail rows are in `cycles.json`. The board transcript includes a duplicated console log from the runner. The JSON uses its first copy, and each row describes one set of 64 samples.
