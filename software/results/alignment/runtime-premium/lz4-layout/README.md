# FPGA cost of LZ4 reply layout

The output-first LZ4 interface saved cycles on all six tested inputs. At 3 KiB it saved 3.41% for repetitive log data and 4.89% for incompressible binary data. The existing input-first layout has to move the decompressed block to the beginning of the reply. The output-first layout lets the decoder write there directly.

| Decompressed bytes | Log data, fewer cycles | Binary data, fewer cycles |
| ---: | ---: | ---: |
| 64 | 1.54% | 0.12% |
| 512 | 2.16% | 2.65% |
| 3,072 | 3.41% | 4.89% |

Three bare-metal BlackParrot FPGA boots ran the same guest. Each fixture ran input-first, output-first, output-first, input-first. Each pass checked the first decode and 64 warm samples, including the 32-byte caller tail beyond the decoded output. The table reports the median across boots of the percentage reduction between the summed warm medians for each layout. This yielded 4,608 verified warm decodes. The biggest variation across boots was under 0.01 percentage point. Complete invocation timing includes request packing, both protected transfers, decoder work and publication of the reply. Initialization and output verification are outside timing. The compared methods also change buffer placement and adapter indexing. The timings measure their net effect.

The LZ4 adapter accepts method 1 with IN, OUT and method 2 with OUT, IN. In both cases the first result word is the decoded byte count. The published output length is sizes[1] for method 1 and sizes[0] for method 2. Both run the same unmodified upstream decoder and the same runtime validation. This benchmark compares two protected hardware calls without seL4.

[Paired cycle counts](cycles.csv) · [Guest changes](guest.patch) · [Binary hashes](identities.json) · [Board session](session.txt). Apply the patch to 2ca00c72c, build the guest with testing/build_library_board_images.py and use the bitstream recorded in session.txt. Run testing/library_payload_costs/summarize_fpga.py with layout1.log.gz through layout3.log.gz to reproduce the cycle table.
