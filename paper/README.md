# Reusing hardware contexts for protected calls on BlackParrot

[Read the paper (PDF)](protected-rpc.pdf) · [Browse the manuscript and evidence links](protected-rpc.md)

## Reproduce the paper results from the FPGA records

The joint paper and current measurements live on `experiment/sel4-kv-batched-ipc`. The [library PR](https://github.com/connoryang1/zynq-parrot/pull/7) and [seL4 PR](https://github.com/connoryang1/zynq-parrot/pull/13) track the implementations on separate branches. To reproduce the paper starting from GitHub, fetch the paper, measurements and workload sources:

```sh
git clone --depth 1 --single-branch --branch experiment/sel4-kv-batched-ipc --filter=blob:none --no-checkout https://github.com/connoryang1/zynq-parrot.git paper-replay
cd paper-replay
git sparse-checkout init --cone
git sparse-checkout set paper sel4/results sel4/workloads testing/rpc_cursor
git checkout --quiet
bash paper/verify-results.sh
```

The clean-checkout audit ran against commit `1ed2660d2df6c8ad12b68bf14a58890cc1dd6833`. The [verification script](verify-results.sh) uses Bash, Git, Python 3, a native C compiler and standard Unix tools. It reads the queue-scan results, index fastpath counters, log-report timings and live-network records from the checkout and fetches the other pinned records from GitHub. It uses temporary sparse checkouts and removes them on exit. No FPGA, RISC-V toolchain or Python packages are needed to analyze the records.

| Experiment | Result the reader can check | Guest boots |
|---|---|---:|
| Protected round trip | Repeated median of 51 cycles in hardware and 229 through the software monitor | 6 |
| Bare-metal library runtime | Across 21 operation and size combinations, 53.5–79.7% of the extra cycles over direct handler calls were already present with the public runtime in the caller | 12 |
| Bare-metal LZ4 library | Writing 3 KiB decoded output at the start of the reply saved 3.4–4.9% of complete protected-call cycles across the two fixtures | 3 |
| Bare-metal JSON, short inputs | Hardware saved 194 cycles per parse over the software monitor (24.6%) | 6 |
| Bare-metal JSON, 64 USGS features | Hardware saved 210 cycles per parse over the software monitor (1.0%) | 6 |
| Stock Linux isolated parser | 26,964 cycles locally, 109,052 with shared memory and futex notification, and 129,835 over a Unix-domain socket on the corrected FPGA | 3 completed |
| Corrected processor replay | The catalog parser saved 210 cycles per record. Paced seL4 JSON p99 fell by 18.6% and 27.2% with the original guest binaries | 6 library + 6 seL4 |
| Independent JSON sessions | Cross-session batching saved 49.7% on ordinary IPC. Protected RPC saved 2.0% over batched IPC across complete worker lifetimes | 6 |
| Paced JSON sessions | With immediate batching, p99 reply time fell by 15.1% and 28.5% at two arrival rates. All 32 sessions saw lower median and p95 latency on every boot | 6 |
| Isolated seL4 JSON parser | With lengths supplied to both transports, protected RPC saved 2.67% over ordinary IPC across the eight-report worker lifetime | 6 |
| Isolated seL4 zlib | With 256-byte input slices, protected RPC saved 4.28% of eight-report lifetime cycles | 4 |
| Live seL4 lwIP | All eight replies agreed byte for byte across VM and FPGA guest records, four per transport | 2 |
| Register-state controls | Kernel entry and exit frame windows measured 112.1 cycles per request. Keeping two index cursor fields in registers saved two cycles per median lookup | 3 per control |
| seL4 call path | All 256 measured ordinary Calls and 256 ReplyRecv operations took the fastpath. Protected calls entered neither IPC routine in the matched phases | 2 |
| Isolated parser recovery | Binding denial, worker fault, budget expiry and successful execution after rebinding appear in every control run | 6 |
| seL4 B+tree | An already-bound service saved 22.5% against the register/shared-page IPC comparator | 3 |
| Trace-paced lwIP | p99 response time fell by 5.2%, 15.9% and 3.6% on three in-memory arrival schedules | 3 |
| Known queue length | Binding when at least eight calls were ready saved 14.5% and 27.3% on two constructed schedules | 3 |
| Scanning a ready queue | The eight-call rule selected the fastest visit assignment on both constructed schedules, with every assignment timed on the FPGA | 3 |
| Scanning the cache replay | Looking ahead used 1.50% fewer cycles than ordinary IPC, while waiting for the eighth request used 4.65% more | 3 |
| Batching in the cache replay | In 32 sampled windows, batching up to four keys saved 34.7–36.3% for ordinary IPC and left no visits qualifying for an eight-call binding | 3 |
| Cache-trace placement | Keeping the busier of two workers bound increased total cycles by 2.7% across three replay windows | 3 |
| Placement using recent traffic | Binding the previously busy worker cost 10.2% more cycles over the first three selected windows | 3 |

The script also reproduces the resource differences from the two placed Vivado summaries, verifies routed setup and hold margins, and checks the physical clock calibration from six guest boots. [FPGA area and timing](../sel4/results/asidtag-r3-area/README.md)

The script checks the guest and board-runner verdicts, runs each experiment's original analysis and compares the resulting tables with the published files byte for byte. The experiment links in the manuscript provide the build settings and board procedure for hardware reruns.

## Regenerate the four figures

From the sparse checkout above, fetch the two library revisions used by the plotting scripts. With Matplotlib 3.7.5 installed, the following commands regenerated all four PNG and PDF figures and the worker-reuse CSV on the build host. The final command checks the outputs against the files in Git.

```sh
git fetch --depth=1 --filter=blob:none origin 62d2ac89978895532fa8274474f78a96fefffcfa 826c309fd4c44fb561a2fdac3a10b846d0993a22
for figure in call-path service-reuse library-overhead paced-latency; do
    python3 "paper/figures/$figure.py"
done
git diff --exit-code -- paper/figures
```
