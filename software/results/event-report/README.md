# Isolated JSON parsing on real earthquake catalog records

A worker parsed 64 distinct USGS GeoJSON features and the caller produced an hourly peak-significance report. Each feature occupied 677–748 bytes before its newline delimiter. All 2,304 returned timestamp/significance pairs and all 36 reports matched an independent Python oracle across six rotated FPGA boots. The isolated implementations shared the same parser, application protocol, one-page mailbox and inputs. The client checked the reported route on every IPC or protected call, including worker initialization and close.

| Events per call | Processing IPC/protected | Full worker lifetime IPC/protected |
| ---: | ---: | ---: |
| 1 | 1.058× [1.057–1.059] | 1.002× [1.0003–1.0031] |
| 2 | 1.046× [1.044–1.047] | 0.997× [0.9962–0.9979] |

The median of the six paired speedups is shown with its observed range. Isolated processing was faster with protected RPC in every comparison. In full-lifetime cycles, protected RPC finished 0.2% sooner at one record per call, and ordinary IPC finished 0.3% sooner at two. Ordinary IPC benefited from grouping two independent events per request, improving full-lifetime speed by 1.023×. Each worker handled one report. A subsequent eight-report run gave protected RPC a 3.13% full-lifetime advantage at two events per call. [Persistent worker results](eight-reports/README.md). Prefixes, network input delivery and larger batch sizes were not measured. The earlier six-byte quote requests and this public corpus run different application logic.

For one 64-record report, subtracting the processing interval from the full worker lifetime in each trial shows where the processing gain went. At one record per call, protected RPC saved a median 132,559 processing cycles and cost an extra 119,665 cycles outside processing. At two records per call it saved 100,277 processing cycles and cost an extra 121,104 outside. The first policy finished ahead on all six boots and the second finished behind on all six. The outside interval includes process setup, worker initialization, close, cleanup and harness bookkeeping. These logs do not isolate the cost of binding. Each median is taken across the six paired differences independently. [Cycle differences and observed ranges](summary.txt)

The [native control](native.csv) compared the same inputs and batch policies on Linux, with twelve paired rotations. Grouping two events instead of one gave the separate-process worker a median 2.05× processing speedup and 1.88× full-lifetime speedup. Linux socket timings and the FPGA seL4 timings describe different software and machines.

[Application, fixtures and USGS source](../../applications/event_report/README.md) · [Paired FPGA cycles](fpga.csv) · [Summary](summary.txt) · [Image identities](images.json) · [Board session](session.txt). Run the application directory's check_fpga.py on event0.log.gz through event5.log.gz in rotation order to validate the results. The timed interval excludes OS boot and external input I/O.
