# Fixed entry versus retained service on the FPGA

The normal seL4 guest performed the same 1 KiB bounded memory search through fixed and resumable protected entry on one PYNQ-Z2 boot. The order was fixed, resumed, resumed, fixed. Each slot contained one bootstrap and 64 recurring operations. The maintained analyzer verified the complete guest and all 260 operation samples. The timed interval includes the call wrappers, search and reply. Binding and process lifecycle are outside it.

| Within-boot pair | Fixed recurring median, cycles | Resumed recurring median, cycles | Extra cycles with resume |
| --- | ---: | ---: | ---: |
| First fixed, first resumed | 3,450 | 3,469 | 19 (0.55%) |
| Last fixed, last resumed | 3,458 | 3,466 | 8 (0.23%) |

The resumed search was slightly slower in both comparisons. This is a single boot and a different FPGA build from the r3 B+tree runs. Each service invocation searches its input again; a resumable service that uses a register-held cursor to continue earlier work has yet to be compared against a fixed service preserving the same cursor in private memory.

[Guest transcript](normal-uart.log) · [Paired results](paired.json). Recompute with `python3 scripts/sel4/analyze_thread_resume.py sel4/results/thread-resume-search-fpga/normal-uart.log`. The recorded route used top 10770356c1965bdacb5e088af69a7325af8875f8 and BlackParrot 7e3cb72c93ecff856702be18907fc73143525601. Bitstream SHA-256 was 15bdef20513ef9713fa871c4e03827159731764bc025b2215ddb297c613e932e.
