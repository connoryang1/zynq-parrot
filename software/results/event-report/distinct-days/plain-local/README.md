# How much does isolation cost relative to parsing records directly?

The isolated parser took **41.0% more processing cycles** than a plain in-process parse with protected RPC, and **47.8% more** with ordinary IPC. Keeping the adapter in the caller already cost 34.5% over plain execution. Protected RPC removed 14.2% of the IPC premium over plain execution, compared with 51.3% when measured against the local adapter. Each percentage is the median of six within-boot comparisons.

| Implementation | Median processing cycles for 512 events |
| --- | ---: |
| Plain in-process parser | 12,358,746 |
| Adapter in caller | 16,624,824 |
| Ordinary seL4 IPC | 18,266,178 |
| Protected RPC | 17,427,159 |

[Within-boot totals](fpga.csv) · [Paired ranges](summary.txt) · [Guest identities](images.json)

The original direct control passed each two-record batch through the public client API and dispatched the plugin in the caller's address space. An application with an in-process parser can also read each record where it already resides. This guest adds that ordinary C path alongside the local adapter, ordinary seL4 endpoint IPC, and protected RPC.

All paths use the same upstream jsmn parser and field-extraction logic for each of 512 distinct records, extract the event time and significance, check both values against the oracle, and compute the same eight daily reports. The plain caller reads each record directly, checks its trailing newline, and passes the record and its length to the parser. The three adapted paths concatenate records into two-record messages, locate their boundaries in the plugin, and return two results per call. The difference between plain and adapted local includes payload preparation, scanning, dispatch, and their effects on code and memory behavior. The comparison isolates no one of those costs. The local variants run in the client. The plain path extracts the original plugin’s single-record parsing code into a caller-only translation unit. The adapted paths use the original plugin, and the worker binary is checked against the previous eight-day guest.

The table uses the processing loop, excluding worker creation, binding, initialization, close and teardown. Six boots rotate six conditions across all six suite positions. The remaining two conditions run the isolated paths with one record per call and also have their route counts verified. Each boot uses the same client, kernel, worker and corpus. The initialized trial-order word selects the rotation.

For reproduction use the [measured application sources](https://github.com/connoryang1/zynq-parrot/tree/1081ab8de/software/applications/event_report) and prepare the [distinct-day event guest](../README.md) with eight reports. Apply [the application patch](application.patch) in software/applications/event_report and [the guest patch](guest.patch) from the generated sel4test-tests directory after prepare_guest.py has installed the event workload. Link plain.c only into sel4test-tests and retain the original plugin source in both the caller and the worker. Build, package and run all six rotations as in the original guest. Run `python3 compare.py` to check the compressed serial logs and regenerate the table.

An initial build also refactored the worker to call the extracted helper. Its two-record protected run failed a guest check, so we discarded that build and its timings. The reported experiment keeps the changes on the caller side and verifies that the server and kernel hashes match the prior distinct-day guest. The cause of the discarded build's failure remains undetermined.
