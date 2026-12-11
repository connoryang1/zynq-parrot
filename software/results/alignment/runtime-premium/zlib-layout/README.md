# Output placement for streaming zlib decompression

Allowing zlib to write directly at the beginning of the reply saved 1.26–2.55% of complete protected-operation cycles over six cases. This extends the LZ4 result to a stateful decoder. At 3 KiB, zlib saved about 1,360 cycles for the log input and 1,140 for binary input. Removing this move addresses a modest part of the total cost.

| Decoded bytes | Log data, fewer cycles | Binary data, fewer cycles |
|---:|---:|---:|
| 64 | 2.55% | 1.54% |
| 512 | 1.69% | 1.26% |
| 3,072 | 1.99% | 2.29% |

Three bare-metal BlackParrot FPGA boots each ran six fixtures, four passes per fixture and 64 warm samples per pass, yielding 4,608 verified warm transactions. Each timed transaction reset the same private stream and consumed the compressed input in two chunks through three hardware calls in total. Both layouts checked consumption and returned byte counts. The benchmark also verified the decoded bytes, 32 bytes of untouched caller space and the private arena high-water range outside timing. Worker initialization was outside timing. Each fixture ran input-first, output-first, output-first, input-first. The table gives the median across boots of the reduction between paired sums of warm cycle medians. Buffer order also changes addresses and adapter indexing. These figures measure their combined effect on in-memory decompression.

Apply guest.patch to the guest_base in identities.json. Build with testing/build_library_board_images.py using its 64-sample default and the BlackParrot NBF tool identified in identities.json. Use the package and runner recorded in the board transcript and raw logs. From the repository root run `python3 testing/library_payload_costs/summarize_fpga.py --library zlib software/results/alignment/runtime-premium/zlib-layout/zlyt?.log.gz`. [Verified cycles](cycles.csv) · [Board session](session.txt) · [Guest identities](identities.json) · [LZ4 comparison](../lz4-layout/README.md)
