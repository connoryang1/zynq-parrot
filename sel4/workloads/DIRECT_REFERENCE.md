This experiment measures protected execution overhead relative to equivalent
direct execution on the same FPGA. It keeps ordinary IPC as a secondary
reference and preserves the earlier isolated-path networking results.

# Direct reference for userspace UDP service operations

BP-SEL4-004 uses the existing fixed-entry protected-call facility with no RTL,
kernel-policy, protocol-library, or generic-runtime changes. The same compiled
lwIP library is linked into the caller and isolated server. Direct execution
calls `bp_lwip_udp_process()` without RPC encoding, dispatch, or region checks.
Protected execution retains its required validation and transition work.

Each stack initializes once, processes 396 packets, and closes once. For each
64/512/1400-byte payload, the order is:

```text
direct → IPC → direct → hardware → hardware → direct → IPC → direct
```

Every phase has 33 operations. Adjacent primary pairs are slots 2/3 and 5/4;
secondary IPC pairs are 0/1 and 7/6. Each pair has identical request bytes and
starts at the same preceding per-instance packet count and IP-ID state. The
caller checks equal initial reply IDs and each instance's monotonic sequence.
The finished server is synchronized and suspended before the final direct
phase, so its close tail cannot compete with that phase.

All paths include packet construction, real IPv4/UDP input/echo/output, and
the same independent reply verification. Each has six cycle reads, using the
physical core-wide `0xCC0` counter on BlackParrot. The first operation in every
phase is retained separately; 32 later operations form its recurring median.
The component named `stack` brackets the raw protocol API for direct and the
validating handler for isolated paths. Their difference is not pure lwIP or
pure hardware-transition cost. Process, address-space, and cache effects are
included in the observed path costs.

## Physical result

Three repetitions pass all **2,376 operations**, with 1,188 operations per
stack role across three independently initialized repetitions. Every repetition passes the complete
three-test suite, core/host PASS, runner exit zero, and strict sample/component
checks. Hardware is the previously qualified V2 route `3e74793d` / BlackParrot
`db24e3bae`; this is independent of the continuation candidate's qualification.

| UDP payload | Protected excess cycles | Protected overhead / direct | IPC overhead / direct |
| --- | ---: | ---: | ---: |
| 64 bytes | 793.5 | 15.32% | 61.08% |
| 512 bytes | 943 | 3.64% | 12.23% |
| 1,400 bytes | 470 | 0.73% | 4.94% |

These are medians of six adjacent phase-median comparisons across three
repetitions. Protected/direct recurring overhead ranges are 15.27–15.44%,
3.63–3.78%, and 0.70–0.74%, respectively; ranges are not confidence intervals.
Low overhead is demonstrated for the larger complete operations. The
64-byte case retains a material cost, so a uniform negligible-overhead claim
is unsupported.

Including **all 33 operations and actual BIND/UNBIND**, median protected/direct
batch overhead is **22.17% / 5.12% / 2.06%**, respectively. Every first call is
included in these batch figures. Stack initialization/close and comparison
process setup/cleanup remain separate:

| Lifecycle interval | Median cycles |
| --- | ---: |
| Direct stack initialization | 2,453 |
| Server stack initialization | 2,222 |
| Direct stack close | 589 |
| Server stack close | 2,828 |
| Comparison process/stack setup | 2,560,308 |
| Comparison process/stack cleanup | 1,198,770 |

Server initialization is contained within comparison setup; direct
initialization and both close intervals are outside the process setup/cleanup
intervals as described by the raw lifecycle markers. These are shared
comparison-resource intervals, not separately measured full application
lifetimes. Do not sum overlapping intervals or infer whole-job overhead.

## Reproduction and retained evidence

Configure with `SEL4_RPC_NETWORK=ON SEL4_NETWORK_DIRECT_REFERENCE=ON` through
the maintained BlackParrot configurator. The dedicated caller/server sources
are `sel4_rpc_network_direct_test.c` and `sel4_rpc_network_direct_server.c`.
QEMU validates 396 direct/IPC operations; its timing values are diagnostics.
The original 198-operation networking carrier also passes with the direct
option disabled. All 16 focused analyzer tests and eight whole-session
reservation/recovery tests pass.

Reproduce the physical summary from the repository root:

```sh
python3 scripts/sel4/summarize_network_direct.py \
  sel4/results/sel4-network-direct-fpga-trial1.log \
  sel4/results/sel4-network-direct-fpga-trial2.log \
  sel4/results/sel4-network-direct-fpga-trial3.log
```

`sel4-network-direct-validation.json` pins the source, common compiled protocol
library, package, bitstream, ELF/NBF, reviewed runner and exact session.
Session `board-20261121T082911Z` holds the existing exclusive shared reservation
through reboot readiness, staging, loading, all three trials and checks; the
reservation is released. Raw logs, first samples, lifecycle data and derived
results are retained under `sel4/results/sel4-network-direct-*` and
`logs/sel4-network-direct-20261121`. Its accepted session console is
`final-session-console.log`; the earlier `session-console.log` belongs to the
superseded draft.

The initial six-phase draft used unequal per-instance request counts. It was
superseded before examining its physical timing JSON, and its correct runs
remain as diagnostics; the final checker rejects that shape. Earlier
IPC/hardware networking results remain unchanged and do not substitute for
this direct baseline.

The interface is memory-backed. NIC, Ethernet, DMA, wire latency, blocking
sockets/drivers and externally delivered throughput are unmeasured. Existing
one-binding, synchronous bounded-service, interrupt-deferral and caller CPU
accounting limits remain; the measurements do not establish ordinary IPC's
scheduling/accounting equivalence or a retained-thread FPGA speedup.
