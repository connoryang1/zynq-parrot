# Did the B+tree baseline take the seL4 fastpath?

Yes. Across two instrumented FPGA guest boots, the fastest ordinary IPC design completed every one of its 256 measured Call and 256 ReplyRecv invocations through the kernel fastpath. Its protected shared-page counterpart entered neither IPC routine during the corresponding 256 requests. Each guest ran two passes per design and each pass handled 64 measured requests after eight warmups.

| Phase, per boot | Calls taking fastpath / attempts | ReplyRecv taking fastpath / attempts |
| --- | ---: | ---: |
| Ordinary registers for small requests, shared page for large, each of two passes | 64 / 64 | 64 / 64 |
| Ordinary shared page for all requests, first pass | 64 / 64 | 64 / 64 |
| Ordinary shared page for all requests, final pass | 64 / 64 | 63 / 63 |
| Protected shared page, each of two comparison passes | 0 / 0 | 0 / 0 |

The server's last ordinary shared-page request ends with a standalone Reply, so that pass executes 63 ReplyRecv operations. Both guests matched the application checksum, request and lookup counts, and passed their full suites.

The diagnostic kernel counts entries into fastpath_call and fastpath_reply_recv, then separately counts progress past each function's final fallback check. A guest marker clears the four single-core counters immediately before the first measured request and another emits them after the last. Counters cover the measured window on the core. They do not count interrupts, other syscall classes, or initial binding and setup. The extra instrumentation changes the guest. Use the original [three uninstrumented boots](../../../kvapp-request-size/four-key-copied/register-ipc/shared-page/matched) for the 1.290× timing result and the [linked frame instructions](../README.md) for the register-access counts.

Apply the [guest patch](guest.patch) to the matched shared-page guest and the [kernel patch](kernel.patch) to its materialized seL4 kernel. Run `python3 summarize.py count1.log count2.log` in this directory to regenerate [all phase counts](counts.csv). [Board session and hashes](board.log) · [Boot 1](count1.log) · [Boot 2](count2.log)
