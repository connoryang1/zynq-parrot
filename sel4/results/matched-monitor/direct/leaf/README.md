# Cost of a loop making short RPCs

On each of three FPGA runs per guest, the protected loop took **37.1–37.2 cycles per completed call**, compared with **211.8** through the software monitor and **16.7–17.5** locally. The software loop took 5.70 times as many cycles as the hardware loop, averaging the two hardware passes. These are measurements of a warm, already-bound service.

Run `python3 summarize.py` in this directory to reproduce the [per-pass results](cycles.csv) from the six transcripts. The [board record](board.log) verifies the programmed bitstream and guest image hashes.

The service takes a branch, adds two register arguments and returns the sum. The caller varies the first argument on each iteration and checks all 64 replies. The hardware and software monitor each use a prepared service in another address space. The local control makes an ordinary function call.

A counter read before the loop and another after the last iteration measure total elapsed cycles. Dividing by 64 includes argument setup, checks, loop control and any misses during the loop. The paired guest also selects the path on each iteration and checks the hardware status and reply length. The monitor guest executes two traps per invocation. Before timing, both guests exercise the existing private and shared mapping checks.

An earlier guest read the timer immediately around each call. Its hardware intervals increased by about 41 cycles on successive calls with the same instruction path, even as all results passed. We discarded those intervals. The loop timer saves its start value in memory before the first call.

Build with the [existing FPGA guest toolchain](../../README.md) and pass an output directory and `--include-leaf` to [build.sh](../../build.sh). The images for the two measurements have the following SHA-256 digests.

| Guest | SHA-256 |
| --- | --- |
| leaf.nbf (local and hardware) | `90da28da8f612777c5d8acc64cc323a542176a22a068e52ad9d82347f911e521` |
| leaf_monitor.nbf | `e4b34a1c47f84b67c8fe0db73e85fc6d4179609f21e5f8386e9d0898855ca4f2` |
