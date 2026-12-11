# Four keys per checked protected call — rejected FPGA measurement

This trial matched the four-key ordinary IPC batching policy with a dedicated protected multi-get entry. Each message carried up to four keys and returned the corresponding values through the existing checked-word API. Both used the same tree lookup and direct checksum oracle. No RTL changed. The [guest delta](guest.patch) applies to revision 53d7a40e3 and is separate from the passing benchmark.

On the first r3 FPGA boot the direct control, scalar checked client and both four-key ordinary IPC passes matched the expected checksum. The four-key checked client reported 45 failed application requests across the 72 measured and warmup requests together. Its stream checksum differed from the direct control and the guest declared failure. The batch callback can report a failure for an incomplete disposition, non-OK status or unexpected reply length. The transcript does not distinguish them. No speedup can be calculated from that arm. The prior 1.095× result still describes scalar checked RPC against four-key IPC. A matched four-key comparison remains open.

[Guest transcript](guest.log). Guest NBF SHA-256 was 2dda864e47e009b529908adeff1fd68bed38b7f57ba896fc3c34a7a905c1333b. The r3 bitstream SHA-256 was 34d3f78ceca4c0c7354b09337a9034b04dbf7cafd34d4ac5662c260ca83c8032.

## Native control

The exact archived client callback and B+tree batch handler passed the full 72-request stream through the checked C client, request/reply metadata encoding, and checked server dispatch. The test substitutes the existing native transport hook for the physical transfer and invokes the server in-process. All 324 key lookups matched the physical direct oracle. The run included 18 one-word, 18 two-word, 18 three-word and 54 four-word calls. AddressSanitizer and UndefinedBehaviorSanitizer reported no errors.

Run `bash sel4/results/kvapp-request-size/four-key-rpc-trial/check_host.sh` from the checkout. This control verifies the message contract and batching logic under native compilation. The discrepancy remains open for the target binary, runtime and physical transfer. The native control supplies no performance result.

## RV64 application control

The same positive application control passed under QEMU user-mode RV64, compiled with the physical guest's GCC 15.2.0, RV64IMAFDC/Zicsr/Zifencei ISA, LP64D ABI and O3 optimization. Both host and RV64 runs completed all 108 simulated transfers with the same per-length counts and direct checksum. This checks the application's chunking, dispatch, reply handling and oracle on the target ISA. It does not run the physical seL4 binary: the control uses ordinary C dispatch through the test hook, one address space and the cross toolchain's C library. The hardware instruction, guest TLS binding and kernel integration remain outside this control.

Run `bash check_host.sh rv64` from this directory with `RV64_CC` set to the bare-metal compiler and `QEMU_RISCV64` set to the user-mode emulator. The recorded run used qemu-riscv64-static 4.2.1 (Ubuntu package 1:4.2-3ubuntu6.30).

## Which request sizes account for the failed run?

All three board boots reported the same 45 failed requests and the same stream checksum, `0x1fbd6a9eb156ac8d`. The native control also evaluates all 16 ways to select failing chunk widths from one through four. It uses the original request stream, the tree's reference values, and the application's reply formatter. For a selected width it leaves the remaining output slots at their initial zero and preserves any earlier completed chunks.

Exactly one model matches both physical observations: every four-key chunk returns no usable values, while chunks of one, two and three keys return the expected values. Each of the nine repetitions of the 1–8 key sequence contains five requests requiring a four-key chunk, accounting for all 45 failures. This narrows the next measurement to the four-word call and reply. The aggregate checksum cannot locate the cause inside the client, service or transfer, or exclude other failures outside this family of models. No timing from the failed arm enters the paper comparison.

### Physical check by chunk width

A fourth r3 boot recorded the disposition, status and reply length of the last checked call at each width along with counts across the entire application. All nine one-key, nine two-key and nine three-key messages succeeded and returned the expected number of values. All 45 four-key messages failed the application check. The last such call reported fallback-safe, unsupported and zero reply words, which the checked API defines as a service that never began. Each multi-get stops at its first failed chunk, so a failed leading four-key chunk prevents later chunks in that request from running.

This instrumented guest had the same 45 failed requests and stream checksum as the three earlier boots. Its aggregate counters identify the failing width; only the last status at each width was retained. There is no valid timing for this arm. The existing scalar checked result uses a two-word request for one key. [Board output](width-results.txt) · [Instrumentation](width-counts.patch). NBF SHA-256 was 42156401201aa4b71f58384a59128c4a18e2c98eaa28309916354745d497e5cb.
