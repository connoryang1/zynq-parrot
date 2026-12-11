# Does the queue-scan gain survive ordinary IPC batching?

Use 32 windows of 256 consecutive requests. Take the middle 256 requests of each successive block of 31,250 in the pinned million-request sample. Use the same three worker hash assignments as the original trace study. Fix window selection before inspecting these samples or timing them. Count each underlying request once per assignment.

Run four complete policies in the same seL4 guest. Both transports process either one key per call or up to four adjacent keys for the same worker in registers. Preserve request order. At the beginning of a visit the protected policy binds only if at least eight *service calls* are already available after batching. At width four this requires at least 29 keys. Include grouping, scanning, binding, release and value checks. All requests in each window are ready. Compare each protected policy with ordinary IPC at its own width. Compare the batched routes with scalar IPC as a secondary result.

For each placement, boot and pass, sum cycles across its 32 windows before calculating a ratio. Report results separately for the three placements. Three boots repeat the same guest with forward and reverse pass orders. The windows share object IDs across placements, so treat these as alternative mappings of one sample. Timing covers immediate service of warm reads on one core.

## FPGA results

Batching in ordinary IPC reduced total cycles by 34.7–36.3% across the three placements. It nearly halved the number of service calls. Once both transports could batch, none of the sampled visits reached eight service calls. The scan therefore used ordinary IPC throughout and took 1.17–1.43% more cycles than the ordinary batched implementation. Those differences measure the complete dispatch paths, including the extra queue inspection.

| Worker placement | Batched IPC calls for 8,192 keys | Scalar scan versus scalar IPC | Batched IPC versus scalar IPC | Batched scan versus batched IPC |
|---|---:|---:|---:|---:|
| 0 | 4,157 | 0.14% fewer cycles | 36.34% fewer | 1.17% more |
| 1 | 4,270 | 0.28% more | 34.97% fewer | 1.24% more |
| 2 | 4,268 | 0.51% more | 34.71% fewer | 1.43% more |

Each entry is the median of six within-boot/pass comparisons. All six agreed on direction within each placement. This sample spans 8,192 distinct trace positions under three hypothetical worker assignments. Three boots checked 589,824 returned key values, counting repeated passes and policies. The scalar scan made 796, 677 and 469 protected calls respectively. The original three-window gain of 1.50% on placement 0 shrank to 0.14% in this larger scalar replay. Timing the two samples required separate guest builds. The batched comparison holds the guest, key sequence and buffer width fixed within each boot. [Paired FPGA cycle totals](cycles.csv)

## Full-trace opportunity count

For this accounting check only, split the full trace into consecutive blocks of 256 requests and retain the final partial block. The policy releases its binding at each block boundary, as in the timed replay. With one key per call, 7.37–10.57% of the million input keys fall in eligible visits across the three placements. With up to four adjacent keys per call, only 0.158–0.182% do (37–47 qualifying visits per placement). These are route counts from the original file. Running times are measured only on the sampled windows. [Counts for all three placements](coverage.csv)

Run `python3 sample.py twitter_cluster52.csv` to regenerate trace_requests.h and add `--coverage` to regenerate coverage.csv. Both commands verify the SHA-256 of the [parent study's trace input](../../README.md). Apply guest.patch to the parent queue-scan guest in a private materialized checkout, replace its trace_requests.h with the generated file, then build and package the guest as in the parent experiment. All three boots use the same R3 bitstream and the same NBF, SHA-256 `44a2d633cb08f2b32210ec2d86b3fb1fc0c700ea5ec3affac7b607c92ca0f750`. Verify the archived results with `python3 compare.py boot?.log.gz`. The checker reconstructs every run length and batch count from the header, checks guest and board verdicts, and totals cycles across 32 windows per placement and pass. [Selection and scoring protocol recorded before timing](https://github.com/connoryang1/zynq-parrot/blob/12d1f23096d9fd39cd271b1265799dc20c8ef017/sel4/results/two-service-btree/register-batches/reuse-model/trace/lookahead/batching/README.md)
