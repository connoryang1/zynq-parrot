# One round trip for both B+tree services

The protected and ordinary shared-page services use the same already-mapped memory and the same server lookup function. The caller writes the keys to the page, sends the count in one register word, checks the reply count and reads the returned values. The server checks the caller badge and bounds the count before accessing the page. A second ordinary IPC client passes up to four keys directly in registers and uses the same shared page for larger requests. All three paths complete each request in one synchronous round trip.

| Keys per request | Matched shared-page IPC / protected | Register-or-page IPC / protected |
| --- | ---: | ---: |
| Full mix | 1.311× [1.309–1.316] | 1.290× [1.289–1.308] |
| 1–4 | 1.448× [1.434–1.474] | 1.415× [1.384–1.430] |
| 5–8 | 1.240× [1.232–1.255] | 1.242× [1.226–1.249] |

Entries are median within-boot ratios with ranges across three guest boots of the same image on one board. The faster ordinary IPC design on the full mix was register-or-page in every boot. Against it, the shared-page protected client saved 22.5% of total cycles. The earlier [1.192× comparison](../README.md) used protected register messages with up to four keys per call. Guest builds differ, so the change between those ratios includes code layout and run variation.

Could a better choice between the measured IPC implementations erase the gain? For each of the eight request sizes on each boot, we took whichever ordinary IPC implementation used fewer cycles over its two passes. Summing those minima gives this retrospective comparison a free choice of implementation at every size. Protected RPC still used **21.3% fewer cycles** over the full mix (21.1–22.3% across boots) and finished ahead in all 24 boot-by-size comparisons. These are recombinations of measurements from separate passes. A live dispatcher could have different code layout and cache behavior. Regenerate the [per-boot totals](size-baseline.csv) with [size_baseline.py](size_baseline.py) after reproducing per-size.csv.

At one key, the median saving against register-or-page IPC was 886 cycles per request (38.2% of end-to-end cycles). At eight keys, it was 1,382 cycles per request (19.6%, or about 173 cycles per lookup). All eight request sizes favored protected calls on every boot. The absolute saving varies with size, so these data do not establish a fixed cost per crossing. Add --per-size to the reproduction command for the [individual size buckets](per-size.csv).

Each pass timed 64 text requests, 288 lookups and 64 round trips after eight warmup requests. All backends matched the direct checksum and every size bucket reconciled to its recorded total. Each boot ran page IPC, register-or-page IPC, protected twice, register-or-page IPC and page IPC. Workers, mappings and the protected binding were live before timing. Each point compares complete requests in a deterministic single-client workload. The combined hardware and runtime speedup does not isolate the register bank's contribution.

Apply [the guest patch](matched-page.patch) after the [shared-page software control](../README.md). Run the parent directory's compare.py with --matched-page and the three page logs to reproduce the [paired cycles](comparison.csv). [Board and image hashes](board.log) · [Boot 1](page1.log) · [Boot 2](page2.log) · [Boot 3](page3.log)

A [binding-renewal sweep](renewal/README.md) repeats this comparison while charging for periodically reinstalling the same worker binding.

A [six-boot comparison](budget/README.md) repeated the same workload with the hardware execution budget enabled and disabled.
