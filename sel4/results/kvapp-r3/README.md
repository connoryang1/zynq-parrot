# Multi-get application over the protected B+tree service (r3 board)

Each of 64 measured requests (after 8 warm-up requests) is an ASCII line `MGET <hex16> ...` naming 1–8 keys (288 lookups). The client parses every key, makes one lookup per key in the server-private B+tree (2,048 keys, fanout 16), formats `VAL <hex16> ...` and hashes the reply with FNV-1a. Request parsing, reply formatting and hashing are identical client work on every path. Every path matched the in-process checksum `0xc847fc939ad9c437` with zero failures.

Board: PYNQ-Z2, r3 bitstream `34d3f78c…` (top `20403e75d`, BlackParrot `e232bc1cf5`). Guest: seL4 with ASID reuse, local fences and the 4 MiB pool (`ipcval-kvapp.nbf`, SHA-256 in `SHA256SUMS`). Client source: `40fd355dc`. One boot; the guest suite reported CORE PASS and BSG PASS.

| Path | Total cycles, 64 requests | Median per request | p95 | vs seL4 IPC | Overhead vs in-process |
|---|---:|---:|---:|---:|---:|
| In-process (no isolation) | 185,550 | 2,860 | 5,344 | 4.23× | — |
| seL4 IPC (ASID reuse) | 784,224 | 12,480 | 20,759 | 1.00× | +323% |
| Generic protected RPC | 367,222 | 5,850 | 10,698 | 2.14× | +98% |
| Checked word API | 326,339 | 4,945 | 8,826 | 2.40× | +76% |
| Specialized client and server | 221,821 | 3,406 | 6,072 | 3.54× | +20% |

Ratios use totals. Per-request medians vary with the 1–8 keys per request. Each in-process lookup averaged about 644 cycles of combined application and index work. The specialized client is not a general API. The checked API is the reusable interface. The run used one boot without order rotation.
