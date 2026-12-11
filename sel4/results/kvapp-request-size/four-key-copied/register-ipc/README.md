# Matched B+tree lookups with explicit seL4 message registers

The ordinary IPC client uses seL4_CallWithMRs for the four-key passes. The server uses seL4_RecvWithMRs, seL4_ReplyRecvWithMRs and seL4_ReplyWithMRs to receive and return values. This avoids explicitly staging the first four words through the seL4 IPC buffer. Both this interface and the earlier seL4_Call baseline use kernel IPC and the RISC-V message registers. Badge, status and reply length checks, the tree, the caller's text parsing and formatting, and the protected path's source are preserved. Each pass sends 96 messages to complete 64 measured requests with 288 lookups. Warmup, binding and process setup are outside the timed interval.

| Guest boot | IPC first | Protected first | Protected second | IPC last | IPC / protected |
| --- | ---: | ---: | ---: | ---: | ---: |
| [1](reg1.log) | 345,476 | 256,918 | 251,807 | 351,307 | 1.370× |
| [2](reg2.log) | 348,838 | 253,495 | 251,969 | 348,701 | 1.380× |
| [3](reg3.log) | 348,738 | 253,687 | 252,006 | 348,690 | 1.379× |

The four timing columns give total cycles for one measured pass. All guest and output checks passed. The median within-boot ratio of summed IPC to summed protected cycles is **1.379× (27.5% fewer cycles)**. All eight request sizes favored protected RPC in all three boots. The one-transfer group saved 883–933 cycles per request and the two-transfer group saved 2,041–2,113. Each group repeats the same deterministic stream across boots. This is an in-memory read-only service using an already-live binding on one PYNQ-Z2.

The earlier three boots with the conventional IPC-buffer accessors gave 1.402×. The two IPC implementations are in different guest binaries, so their difference includes code layout and boot variation. Use 1.379× for equal four-key register batching. The later [shared-page IPC control](shared-page/README.md) serves every request in one round trip and reduces the protected speedup to 1.192×.

Apply the [guest delta](register-ipc.patch) after the [copied-message and order changes](../README.md). Guest NBF SHA-256 is 11c6933917cb610147f6340becbda2cd541f1125ab02236dc7ffd5ddac553809. The [board session](board.log) records the guest and r3 bitstream identities. From this directory run `python3 ../compare_copied.py reg?.log` to regenerate the [per-boot analysis](comparison.txt).
