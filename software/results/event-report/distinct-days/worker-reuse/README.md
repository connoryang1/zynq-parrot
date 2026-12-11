# Worker reuse for the same eight parser reports

Reusing one isolated worker cut total cycles by **59.26% with ordinary IPC** and **63.91% with protected RPC**. Once both paths reused their worker, protected RPC saved a further **3.46%** relative to IPC. With a fresh worker per day it cost **9.00% more** than IPC. All six FPGA boots agreed on the direction of each isolated comparison.

| Transport | Fresh per report, million cycles | One worker for eight reports, million cycles |
| --- | ---: | ---: |
| Direct | 16.52 | 16.47 |
| Ordinary seL4 IPC | 54.97 | 22.39 |
| Protected RPC | 59.91 | 21.62 |

Entries are medians across six boots. Percentages use paired totals within each boot. The direct control's median reuse saving was 0.16%, with both signs observed. [Measured totals](fpga.csv) · [Paired ranges](summary.txt) · [Guest identities](images.json)

Each FPGA boot processes the same 512 distinct USGS event records under six conditions. The caller either opens one parser for all eight days or opens and closes a fresh parser for each day. Both policies submit two events per call, issue 256 parser calls in date order, check every returned value, and verify each day's 24 hourly peaks. The transports are a direct in-process library, ordinary seL4 endpoint IPC, and protected RPC. For both isolated transports, opening and closing a worker includes creating and destroying its process. The direct control repeats library initialization and close in the caller's address space.

The lifetime total sums each worker interval from before setup through teardown. It excludes benchmark printing between workers, application idle time between dates, and OS boot. The processing total includes preparing records, invoking the parser and checking results. The reuse policy shares a worker across reports from one corpus. Applications requiring a new address space between inputs have a different isolation requirement.

With a fresh worker for each report, the eight processing loops together saved 0.90 million cycles with protected RPC. Outside the loops, protected RPC cost an extra 5.84 million cycles. That premium was 0.13 million cycles for the first worker and averaged 0.82 million per worker for the remaining seven (medians of within-boot comparisons). These timers locate the difference outside parsing. They group process setup, initialization, close and teardown, and cannot identify which operation accounts for the larger premium on subsequent workers.

To reproduce the guest, use the public-API offline carrier and run the event workload's `prepare_guest.py` with `--reports 8 --distinct-days`. Apply [the worker policy patch](worker-policy.patch) from the sel4test-tests directory before building and packaging the six trial rotations. Run `python3 check.py` in this directory to regenerate the cycle table from the compressed serial logs.
