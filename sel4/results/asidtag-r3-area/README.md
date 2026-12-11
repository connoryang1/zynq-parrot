# FPGA cost of adding protected calls to hardware contexts

| Placed resource | Existing hardware contexts | Contexts with protected RPC | Added | FPGA capacity |
| --- | ---: | ---: | ---: | ---: |
| Slice LUTs | 45,403 | 47,781 | 2,378 | 53,200 |
| Slice registers | 22,009 | 24,650 | 2,641 | 106,400 |
| Block RAM tiles | 88 | 88 | 0 | 140 |
| DSPs | 11 | 11 | 0 | 220 |

Protected RPC uses 5.24% more LUTs and 12.0% more registers than this control. As a share of the whole FPGA, the additional logic occupies 4.47% of LUT capacity and 2.48% of register capacity. The control retains the ordinary context-switch path, resident register banks, nonresident state support and address-space handling. The delta covers all changes for protected endpoints, including control logic and saved state. The comparison gives no breakdown by instruction and does not measure the cost of the underlying hardware contexts.

The protected design leaves 5,419 of 53,200 LUTs free (10.2% of the device). The context-only control left 7,797 free, so the extension consumed 30.5% of that remaining LUT capacity. It leaves 81,750 registers, 52 block RAM tiles and 209 DSPs. These are placed resource counts; the additional logic that can route at the target clock will depend on its connections and placement. Regenerate the [resource differences and slack](comparison.txt) with [compare.py](compare.py).

Both PYNQ-Z2 implementations used Vivado 2024.2, the same part, core configuration, 20 MHz ACLK setting and synthesis and implementation strategies. Both closed setup and hold timing. Each design was routed once for this comparison. The positive timing margins establish that both met their constraints; they do not measure maximum operating frequency. [Control build output](contexts-vivado.txt) · [Protected build output](protected-vivado.txt) · [Paired results](paired-area.json)

The protected implementation produced bitstream SHA-256 `34d3f78ceca4c0c7354b09337a9034b04dbf7cafd34d4ac5662c260ca83c8032`. The board verified this exact bitstream for both the two-client B+tree and persistent GeoJSON measurements. Both software and hardware call paths were timed on that bitstream. The separate contexts-only build supplies the area baseline. [B+tree board record](../two-client-btree/board.log) · [GeoJSON board record](https://github.com/connoryang1/zynq-parrot/blob/88b940a0e691c78b5e5a36b2acd486fcdee426d6/software/results/event-report/eight-reports/session.txt)

On the measured board configuration the core ran at 12.5 MHz. The 20 MHz value is the implementation constraint. [Live clock calibration and routed timing margins](clock/README.md)
