# Can independent sessions batch requests whose inputs depend on earlier replies?

Run 32 logical quote sessions, each producing 64 replies, through one dispatcher and one long-lived isolated JSON parser. Within a session the verified price of a quote selects the next JSON input. Sixteen sessions are active together. In both conditions visit the same sessions and requests in the same order. Either call the worker once per request or combine the sixteen currently ready requests in one call. Each session has its own starting fixture, transition and response digest. The client checks every price and each final digest. The worker receives only current JSON requests.

Measure direct calls, ordinary seL4 IPC and protected RPC at both batch sizes in one guest. Count setup, initialization, processing, finalization and teardown once per worker. Compare paired conditions on six boot orders, giving each of the six conditions each position once. The primary comparison is total cycles to produce all 2,048 replies. The sessions share one caller domain. Requests are ready in memory, and the experiment excludes external arrivals and time spent waiting to assemble a batch.

## FPGA results

Batching across sixteen sessions cut ordinary IPC worker-lifetime cycles by **49.69%** (49.25–49.86% over six boots). Protected RPC reduced the cost of the same workload by **16.36%** relative to IPC with one request per call, and by **2.04%** with sixteen per call. The batched protected worker finished first among the isolated paths on every boot. It used 41.05% fewer cycles than scalar protected RPC. The 128 batched calls complete exactly the same session transitions and outputs as the 2,048 scalar calls. Each isolated lifetime also includes two lifecycle calls.

| Library path | One request per call, million cycles | Sixteen sessions per call, million cycles |
|---|---:|---:|
| Direct in-process adapter | 6.90 | 5.72 |
| Ordinary seL4 IPC | 20.99 | 10.57 |
| Protected RPC | 17.57 | 10.36 |

Cells show the median whole-worker lifetime across six rotated boots. Savings use ratios paired within each boot. The three routes and two widths on six boots checked 73,728 quotes. All conditions generated the same digest. The experiment measures total time to serve fixed work from one shared caller domain. It gives no per-client latency estimate when active sessions arrive at different times or require different isolation domains. [Per-rotation timings](cycles.csv) · [Protocol recorded before timing](https://github.com/connoryang1/zynq-parrot/blob/600dc2a5e/sel4/results/paper-rpc-comparison/independent-clients/README.md)

## How much does avoiding one call save?

Batching removed 1,920 processing calls while completing the same 2,048 quotes. Dividing the processing-cycle difference by 1,920 gives a median saving of **612 cycles per avoided call** for the direct in-process adapter, **5,426** for ordinary IPC and **3,755** for protected RPC. Subtracting the direct saving within each boot leaves **4,800 cycles** for ordinary IPC (4,761–4,866) and **3,139 cycles** for protected RPC (3,106–3,165). These estimates include changes to the adapter, message handling and locality along each route. The experiment times complete processing loops, so it cannot isolate the hardware switch latency.

## Reproduction

Prepare a private copy of the [32-stream R3 quote guest](https://github.com/connoryang1/zynq-parrot/tree/77ad7562d88d2f74e44c6ebae8405c3ef3359b63/software/results/json-quote/worker-lifetimes). Copy its quote.c and materialized sel4_rpc_adapter_test.c to a private directory, apply guest.patch there with `patch -p1`, and point the caller build at the two patched files. Select the six normal application conditions with `^JSONQUOTE[0-5]$` and retain the original execution budget and all six order rotations. The worker and kernel SHA-256 values match those of the 32-stream parent guest. Both widths use the same worker binary and client executable. The caller reads each session's next input index from state updated by that session's checked reply. Input bytes, output bytes and the array of per-session digest oracles are identical at both widths. Individual call timestamps are taken in the timed loop, and printing takes place after worker teardown.

Run `python3 compare.py rotation?.log.gz` in this directory to check all six boot rotations and regenerate cycles.csv. The analysis independently computes the expected response digest from item prices, quantities and session transitions. It checks the guest and runner verdicts, message counts, routed calls, byte counts and phase boundaries. The guest additionally checks each individual session digest before reporting the combined digest. [Guest patch](guest.patch) · [Binary hashes and order word](images.json)
