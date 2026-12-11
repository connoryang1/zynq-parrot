# Where the isolated parser spends its worker lifetime

**Configuring and destroying the seL4 process accounts for 91% of the protected worker's time outside report processing.** Ordinary IPC spends 94% of its corresponding time on those same two stages. At two events per call both paths spend about 2.71 million cycles configuring the process and 1.15 million destroying it. Those common costs explain why improving calls alone offers limited gains on a short job.

| Phase, cycles per eight-report lifetime | Ordinary seL4 IPC | Protected RPC | Paired difference, protected minus ordinary |
| --- | ---: | ---: | ---: |
| Startup through parser initialization | 2,905,835 | 2,979,448 | +73,898 |
| Process all reports and check results | 18,227,925 | 17,419,491 | −808,573 |
| Parser close through final cleanup | 1,214,902 | 1,263,879 | +49,366 |
| Complete lifetime | 22,348,166 | 21,662,071 | −682,357 |

Entries are medians over six position-balanced guest boots, rounded to whole cycles. Differences are computed within boots before taking medians. The processing interval includes loop administration and checks bracketing the report timer. All nine contiguous intervals sum exactly to the corresponding lifetime in each of the 36 runs. The application oracle and route checks passed for every run.

The two paths differ most outside processing when preparing the call path after the worker signals readiness (+76,002 cycles) and when releasing resources before destroying the process (+51,384 cycles). The former includes allocating the shadow stack, binding and constructing the client adapter. The latter includes unbinding, suspending the worker and unmapping shared and shadow pages. These intervals combine multiple operations. Individual kernel or instruction latencies cannot be inferred from them.

The workload uses the [same eight distinct days](../README.md), 512 records and one worker lifetime. Six new guest images rotate direct, ordinary and protected modes at one and two events per call. All measured inputs were resident in memory on one board. The instrumented comparison saved 3.05% of full-lifetime cycles, versus 2.88% in the original uninstrumented comparison. The original guest supplies the headline performance result.

Apply [the timestamp patch](guest.patch) after preparing the eight-report, distinct-days guest. Run `python3 phases.py stage?.log.gz` for [all cycle counts](phases.csv) and `python3 summary.py` for the [paired summary](summary.csv). The phase checker also runs the application's original verdict and route checker. [Image identities](images.json) · [Board session](board.log)
