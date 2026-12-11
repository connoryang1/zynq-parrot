# A persistent GeoJSON worker

Six FPGA boots measured caller and worker processing eight complete reports with one worker creation, one initialization, one close and one teardown. Protected RPC delivered **3.13% higher throughput** than ordinary seL4 IPC at the fastest tested batching policy for both transports. The improvement ranged from 3.05% to 3.27% across boots. At one record per call on both paths it delivered 4.36% higher throughput (4.12–4.49%). At one record per protected call versus two per ordinary IPC, ordinary IPC finished sooner on every boot. Both paths benefit from batching.

| Records per call | Full lifetime, one report | Full lifetime, eight reports | Processing alone, eight reports |
| ---: | ---: | ---: | ---: |
| 1 | 1.0021× | 1.0436× | 1.0607× |
| 2 | 0.9968× | 1.0313× | 1.0460× |

Each entry is the median of six within-boot ordinary/protected cycle ratios. For the eight-report run the isolated worker parsed the same 64 distinct USGS features eight times. The caller reconstructed and checked every timestamp, significance value and hourly report on every pass. All 288 reports and 18,432 returned record pairs passed, including the direct controls. Inputs were already in memory. OS boot and external I/O were outside timing. This measures the benefit of worker reuse on a fixed corpus. It does not establish performance as the working set grows.

Charging the one-report lifetime once and adding seven copies of its measured processing time predicted 4.17% and 3.14% higher throughput for batches of one and two. The six new guest boots tested that prediction directly. Larger application batches were not tested.

[One-report comparison](../README.md) · [Measured cycles](fpga.csv) · [Per-rotation projections](projection.csv) · [Summary and ranges](summary.txt) · [Guest identities](images.json) · [Board session](session.txt). Run check_fpga.py with --reports 8 and long0.log.gz through long5.log.gz in rotation order to reproduce the paired results.

A follow-up used 512 distinct events over eight days. At two events per call, protected RPC saved 2.88% of full-lifetime cycles. [Distinct daily reports](../distinct-days/README.md)
