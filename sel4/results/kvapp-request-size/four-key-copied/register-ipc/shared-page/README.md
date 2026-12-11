# B+tree requests with shared memory and ordinary IPC

Ordinary seL4 IPC can send an entire multi-key request in one round trip. This client sends up to four keys in registers. For five to eight keys it puts the keys in a previously mapped shared page, sends a one-word count via CallWithMRs, checks the reply and reads the values from the same page. The server checks the kernel-supplied badge, operation and count, runs the same lookups, and replies through ReplyRecvWithMRs. Each request has one synchronous caller and one service. Protected RPC continues to copy up to four keys per call.

| Keys per request | Shared-page IPC / protected, median | Range across three boots |
| --- | ---: | ---: |
| Full request mix | 1.192× | 1.188–1.193× |
| 1–4 | 1.457× | 1.454–1.466× |
| 5–8 | 1.080× | 1.070–1.081× |

On the full mix the protected service used 16.1% fewer cycles than the shared-page IPC design. The ordinary client used 64 round trips per measured pass and the protected client used 96. The earlier 1.379× measures equal four-key batching. The shared-page control is the faster measured software implementation for this request mix.

Each boot times the same 64 requests per pass after eight warmup requests. Both software designs and protected RPC run twice in nested order (shared-page IPC, four-key IPC, protected, protected, four-key IPC, shared-page IPC). The ratio for each boot divides summed IPC cycles by summed protected cycles. All three boots of one guest on one board passed all output, bucket and suite checks. Worker creation, shared-page mapping and hardware binding precede timing. Both endpoints are live, and the deterministic read-only workload has one request in flight. A [follow-up renewal experiment](renewal/README.md) measures how often the binding can change. Both experiments use the copied-message protected client. A [separate matched experiment](matched/README.md) passes data through shared memory on both transports, giving protected RPC one round trip per request as well.

Apply the [guest delta](shared-page.patch) to the [explicit-register guest](../README.md). Run `python3 compare.py mailbox?.log` in this directory to reproduce the [paired cycles](comparison.csv). The [board record](board.log) identifies the guest and bitstream. [Boot 1](mailbox1.log) · [Boot 2](mailbox2.log) · [Boot 3](mailbox3.log)
