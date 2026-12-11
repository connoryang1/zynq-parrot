# Per-request latency with independent quote sessions

Replay 2,048 scheduled arrivals round-robin across 32 logical sessions sharing a caller. Each session's next quote depends on its previous verified reply. Release one request every 12,000 or 4,500 FPGA cycles. The two fixed rates bracket the previously measured scalar ordinary IPC processing cost (about 8,200 cycles per quote). They represent controlled load levels. The guest uses the same 16 JSON inputs and independently checked per-session final digests as the [parent benchmark](../README.md).

Compare direct calls, ordinary IPC and protected RPC at each rate. Use a single synchronous dispatcher, which checks the cycle counter and immediately takes up to 16 requests already due. Requests are dispatched in scheduled order. With 32 sessions and batches of at most 16, each batch contains at most one request from any session. A session's next input is constructed only after its previous reply has been verified. All routes use the same dispatcher and time origin after worker initialization.

The primary endpoint is the 99th-percentile cycles from scheduled release to verified batch completion, computed across all 2,048 requests per condition using nearest rank. Report medians of hardware/IPC comparisons paired within six boot rotations at each rate. Also report median response time and requests per call. The guest records batch width and completion timestamp and prints after teardown. This measures an in-memory service with regular arrivals, a warm worker binding and one caller domain.

## FPGA results

Protected RPC reduced p99 response time relative to ordinary IPC by **15.14%** at one arrival per 12,000 cycles (13.84–21.54% across six boots) and **28.46%** at one per 4,500 cycles (25.93–30.11%). Each session still needed its previous verified reply. At the higher arrival rate ordinary IPC batched more requests per call and clients waited longer for their replies.

| Cycles between arrivals | Path | Requests per call | Median response, cycles | p99 response, cycles |
|---:|---|---:|---:|---:|
| 12,000 | Direct | 1.00 | 3,153 | 5,971 |
| 12,000 | IPC | 1.00 | 7,651 | 10,958 |
| 12,000 | Protected | 1.00 | 6,218 | 9,321 |
| 4,500 | Direct | 1.00 | 3,161 | 5,970 |
| 4,500 | IPC | 3.37 | 22,608 | 31,676 |
| 4,500 | Protected | 2.27 | 16,186 | 22,662 |

Table entries are medians of per-boot measurements, rounded after aggregation. The relative reductions pair both paths within each boot. All 73,728 replies passed the price and digest checks. The clock starts after worker setup. A batch completes when the caller finishes checking and formatting all of its replies. The measurement includes queueing behind earlier calls and excludes any network delivery.

## Did each session see faster replies?

All 32 sessions had lower median and 95th-percentile response times with protected RPC on each of the six boots at both rates. At the lower arrival rate, the smallest per-session p95 reduction on any boot was 6.1%. At the higher rate it was 22.1%.

Match replies by session ID (request position modulo 32) before computing each session’s percentiles separately on each transport. Each session has 64 replies, so nearest-rank p95 uses the 61st fastest reply. The percentages compare the same session, rate and boot. These sessions share a caller and have equal arrival rates. The data establish how broadly the benefit was distributed within this workload. Run `python3 compare.py --sessions` to reproduce the [384 paired session observations](sessions.csv).

## How much time did a quote spend behind unfinished batches?

At the higher arrival rate, protected RPC saved 1,888–2,476 cycles per quote in time spent waiting for earlier batches to finish. This accounted for **29.7% of the mean response-time improvement** (29.4–32.3% across six boots). At the lower rate, the corresponding difference ranged from −0.3 to +5.4 cycles per quote. Nearly all of the low-rate saving came after earlier batches had completed.

For each quote, let A be its scheduled arrival, P the verified completion timestamp of the preceding batch, and C the verified completion of its own batch. Its measured response time C − A splits into max(0, P − A) spent behind unfinished batches and C − max(A, P) remaining. Use zero for P in the first batch. The remaining interval includes dispatch, service, and verification of all replies in the current batch. The records do not separately time these activities. Compute the split per quote, average over all 2,048 quotes, and compare transports within the same boot. This decomposition applies to means. The reported p99 is computed from the complete response times. Run `python3 compare.py --backlog` for the [per-boot comparison in cycles](backlog.csv).

## Reproduction

Apply [the guest changes](guest.patch) on top of the [independent-sessions guest](../README.md) and build and package with the same settings. The worker and kernel binaries match the parent experiment. The [manifest](images.json) records their hashes and the hashes of the six guest images. Run `python3 compare.py` to regenerate [the timing table](latency.csv) from the compressed FPGA transcripts. The checker validates boot order, route counts, completion order, reply totals, byte counts and final digest, then reconstructs each request's response time from its scheduled arrival and its batch completion. [Protocol committed before board timing](https://github.com/connoryang1/zynq-parrot/tree/09933d0f8/sel4/results/paper-rpc-comparison/independent-clients/paced)
