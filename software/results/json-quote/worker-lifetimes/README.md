# JSON worker lifetimes

One worker processes 2 or 32 copies of the original 64-record request stream between initialization and teardown. Each copy starts with the same first request, verifies each quote against its fixture and checks the final digest. Batch size one uses the previous answer to choose the next input. Batch size 16 uses the known input stream. Both return the same sequence of quotes.

The native CSVs cover eight rotations each of direct calls and separate-process IPC at both batch sizes. Native timings use the host clock. The FPGA experiment measures core-wide cycles on r3. Its primary outcome is total cycles from the start of worker setup to the end of teardown, divided by verified records. Each rotation pairs IPC and hardware at the same batch size.

Configure a fresh checked r3 carrier with `testing/configure_json_quote_os.py --public-api-r3 --streams 2` or `--streams 32`, supplying its checkout, build and carrier directories. Package the guest with `testing/package_log_report_os.py --json-quote`. Pass each lifetime's six ordered FPGA logs to `software/applications/json_quote/summarize_fpga.py --r3-controls --streams N`.
