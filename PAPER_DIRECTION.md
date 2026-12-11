This file records the research objective and the acceptance criteria for the next experiment. It separates the context-switch mechanism already demonstrated on BlackParrot from the cache-overlap and application-speedup claims still to be tested.

# Research direction

The objective is to make cooperative context switches cheap enough that one
worker can request data, yield while it arrives, and resume with less exposed
memory latency. The next worker issues its own independent memory request:
the target is overlap between requests, not arithmetic inserted to cover a fill.
Cold-cache cost is a hypothesis to measure for the selected
workload; the existing switch-spacing numbers do not establish that it dominates
or that prefetching will produce a speedup.

The original architectural motivation is Humphries et al., “A Case Against
(Most) Context Switches,” HotOS 2021,
DOI [10.1145/3458336.3465274](https://doi.org/10.1145/3458336.3465274).
The current project implements a subset: cooperative contexts sharing one
pipeline, with inactive integer state in private SRAM. The paper's broader
permission, lifecycle, and notification interface remains separate work.

## Protected local RPC extension

The manuscript draft brings together the hardware cost, the isolated library workloads and the microkernel comparisons. [Protected RPC draft](paper/protected-rpc.md)

### What the FPGA evaluation establishes

Two client processes sharing one B+tree service on one core achieved 10.6% higher aggregate throughput with protected RPC against ordinary IPC using explicit message registers on both ends (8.4–11.1% across three FPGA guest boots). Both clients issued one lookup per call and yielded after each lookup. Binding occurred before timing. [Methods and paired FPGA logs](sel4/results/two-client-btree/register-server/README.md)

An eligible protected call lets a thread invoke a prepared service in another address space without executing a seL4 IPC syscall or asking the scheduler to select the service on that handoff. Before calls can use this path, the kernel must authorize the binding. Hardware checks the installed descriptor on entry and holds the return continuation. The evaluated checked interface accepts up to four argument and four reply words. seL4 retains responsibility for scheduling, binding changes and revocation. The checked client reports whether the service completed, failed after starting, or never began. This distinction lets a caller avoid duplicating an operation. A separate retarget-capable FPGA configuration ran two differently badged clients through one service and exercised revocation and rebinding. [Checked interface](sel4/include/protected_rpc.h) · [Multi-client FPGA transcript](sel4/results/sel4-rpc-retarget-budget-fpga.log)

The [application overview figure](sel4/results/paper-rpc-comparison/README.md) compares complete library lifetimes with separately labeled warm-service and packet-batch measurements, including the public-input GeoJSON workload.

| Research question | FPGA observation | Scope |
| --- | --- | --- |
| Does a protected service still help when ordinary IPC batches? | A checked B+tree lookup per key was 1.095× faster for the complete request mix than ordinary IPC sending up to four keys per message. | On the same three boots the generic protected interface achieved 0.9905–0.9965× against four-key IPC. A separate [order-controlled boot](sel4/results/kvapp-request-size/order-control) gave 1.094× for checked words. Each pass timed 64 requests after warmup with a live tree and binding. A dedicated four-key protected handler failed its output check and supplies no timing result. [Paired measurements](sel4/results/kvapp-request-size/README.md) |
| Can the public copied-message interface batch the same four keys? | With a four-key limit on both paths, three order-controlled boots gave a median 1.379× over explicit-register seL4 IPC (27.5% fewer cycles). | Each boot ran IPC/RPC/RPC/IPC, with identical verified requests and an explicit hardware route. Per-boot ratios were 1.370×, 1.380× and 1.379×. The conventional IPC-buffer interface gave 1.402× in an earlier guest. [Matched four-key run](sel4/results/kvapp-request-size/four-key-copied/register-ipc) |
| Can ordinary IPC send the full request in one round trip using shared memory? | Protected RPC was 1.192× faster for the full mix and 1.080× faster for five to eight keys. | Three boots compared a live shared-page IPC service, register-only IPC and the same copied-message protected client. The shared-page design is the fastest measured software control for this mix. [Shared-page control](sel4/results/kvapp-request-size/four-key-copied/register-ipc/shared-page) |
| What if both transports serve every request in one round trip? | Shared-page protected RPC was 1.311× faster than ordinary shared-page IPC and 1.290× faster than the faster software design that used registers for small requests. | Three FPGA boots used identical lookup code and checked the same text replies. Worker, mapping and binding setup were outside timing. [Matched one-trip services](sel4/results/kvapp-request-size/four-key-copied/register-ipc/shared-page/matched) |
| How often can the service renew its binding? | Against one-round-trip shared-memory IPC, protected RPC lost at eight requests per renewal (0.912×), narrowly won at sixteen (1.010×) and reached 1.078× at 32. | Both sweep orders agreed on three boots. Unbind and rebind are timed for a live worker and tree. [Shared-memory renewal comparison](sel4/results/kvapp-request-size/four-key-copied/register-ipc/shared-page/renewal) · [Register-only control](sel4/results/kvapp-request-size/four-key-copied/register-ipc/renewal) |
| Does the result extend to ordinary libraries? | A worker processing 2,048 dependent JSON requests saved 15.7% of lifetime cycles. Offline batches of 16 saved about 1%. With 64 records per call, [ordinary IPC finished first on all six boots](https://github.com/connoryang1/zynq-parrot/tree/4a95a93d6/software/results/json-quote/offline-batches) (median IPC/protected ratio 0.996×). A zlib worker processing eight 1 MiB log reports saved 4.42%. | These comparisons include setup and teardown and use their own matched IPC controls. jsmn, zlib, LZ4 and BLAKE2s use unmodified upstream code. Complete application timings cover jsmn and zlib. [Application evidence](https://github.com/connoryang1/zynq-parrot/tree/6443ebde8/software/results/library-boundary-cost) · [Adapter scope](https://github.com/connoryang1/zynq-parrot/blob/4a5ae7ede/software/vendor/README.md#library-specific-porting-work) |

### Original experimental plan

The original proposal below predates the checked API and names Linux as a possible host. The physical microkernel application results above use seL4.

The next paper extension tests whether the same handoff machinery can remove
the usual performance penalty for isolating a frequently called library or
service in a separate address space. A caller uses a hardware-authorized
`pcall` to enter one fixed server entry with four register arguments; the
server uses `preturn` to return one register result through a continuation that
userspace cannot forge. The server's private mappings must remain inaccessible
to the caller, and the caller must not be able to select an internal server PC.
The follow-on [seL4 hardware IPC plan](SEL4_HARDWARE_IPC_PLAN.md) preserves a
microkernel-neutral adapter, fast-path eligibility contract, fallback rules,
and staged path from this one-pair mechanism to an existing microkernel.

The work is staged so each result supports a distinct claim:

1. The bare-metal primitive must pass on the routed FPGA with two independent
   Sv39 roots, distinct private pages, an explicit shared page, invalid-call
   rejection, fixed entry, protected return, and two different argument sets.
   Matched direct and unsafe raw-context calls remain the timing controls.
2. Linux registers a caller/server pair through a privileged path. Because the
   current capability descriptor is M-mode-only, the smallest integration is a
   Linux syscall or experimental driver calling a BlackParrot SBI extension.
   OpenSBI installs the fixed descriptor and initializes the parked server
   context with the server process's SATP, ASID, U-mode entry, and stack. Linux
   must keep that server task out of its ordinary runnable set while the
   hardware context owns it, and must revoke the binding before either address
   space is destroyed or remapped.
3. The end-to-end workload compares the same service body as an in-process
   function, protected hardware RPC, and ordinary local IPC. Initial controls
   should include a pipe or Unix-domain socket round trip and a minimal shared
   memory/event notification path. Report warm median and tail cycles, useful
   service cycles, first-call cost, and calls per second; do not use the
   bare-metal transition interval as the Linux end-to-end result.
4. Security checks deliberately try an invalid capability, a caller-selected
   server PC, a forged return, and direct reads of server-private data. Process
   exit, signal, page fault, preemption, and descriptor revocation must either
   work or fail closed before claiming a general Linux facility.

The first useful paper claim is narrower than a microkernel: one pinned local
caller/server pair can cross real page-table protection with latency near a
small function call and far below conventional local IPC. General scheduling,
multiple clients, nested calls, interruption, and capability delegation are
follow-on work rather than prerequisites for that measurement.

### Position relative to hardware IPC

XPC already checks call authority in hardware, switches page tables, and returns through protected linkage state. Its Rocket prototype implements calls on an FPGA and its library manages general-purpose registers. Its extended paper also discusses a timeout for nonreturning callees. SkyBridge evaluated microkernel IPC acceleration on seL4 with a multi-tier SQLite workload. Both establish substantial prior art for the broad claim of faster kernel-bypassing process calls. [XPC, sections 3–4](https://ipads.se.sjtu.edu.cn/_media/publications/xpc-isca19.pdf) · [Extended XPC, section on fault isolation](https://ipads.sjtu.edu.cn/_media/publications/2022_-_a_-_tocs_-_xpc.pdf) · [SkyBridge](https://ipads.sjtu.edu.cn/_media/publications/skybridge-eurosys19.pdf)

Two further precedents matter for the hardware-context and library claims. Ottlik’s 2010 OpenProcessor study proposed register banks for microkernel thread switches and IPC. Its FPGA implementation measured banking on kernel entry and exit; thread-switch and IPC support remained at the design stage (chapter 4). Donky later demonstrated userspace protection-domain switches on a RISC-V FPGA and applied them to untrusted third-party libraries within one process. Here the library runs in a separate seL4 address space and the kernel authorizes a specific service binding. The protection boundary and timed workload differ across the studies. [Ottlik, chapters 3–5](https://os.itec.kit.edu/downloads/sa_2010_ottlik-sebastian_register-banks.pdf) · [Donky, USENIX Security 2020](https://www.usenix.org/conference/usenixsecurity20/presentation/schrammel)

XPC is the closest comparison for a synchronous, cross-address-space handoff. Its evaluation separates a full register-saving trampoline from an optimized partial-context variant. A direct performance comparison would need equivalent preserved state, call authority, arguments, service work and timed intervals on the same core. The 1.379× result here compares protected RPC against explicit-register seL4 IPC. It establishes an application gain over that software baseline and leaves relative performance against XPC open. [XPC, section 5.2 and figure 5](https://ipads.se.sjtu.edu.cn/_media/publications/xpc-isca19.pdf) · [Matched seL4 comparison](sel4/results/kvapp-request-size/four-key-copied/register-ipc)

The extended XPC evaluation also exercised two application classes used here. Its SQLite experiment ran a journaled database with 1,000 records on seL4 and Zircon. Its lwIP experiment ran TCP on Zircon through a separate loopback device server, with batching as buffer size increased. Our B+tree exercises the index service directly. Our seL4 UDP experiment fixes one call per packet and the same shared-page data path across transports. This lets us measure the cycle saving at fixed call frequency as the payload grows. It does not replicate the SQLite or TCP results. [XPC, sections 8.3–8.4](https://ipads.sjtu.edu.cn/_media/publications/2022_-_a_-_tocs_-_xpc.pdf) · [UDP cycle breakdown](sel4/results/network-packet-costs/README.md)

The FPGA area baselines also differ. XPC reports 888 additional LUTs over 44,643 on Freedom, with the optional engine cache excluded. Our paired BlackParrot builds measure the incremental cost of protected invocation over an existing banked core. The published area figures alone cannot establish which design uses fewer resources on a common core. [XPC, section 8.6 and table 10](https://ipads.sjtu.edu.cn/_media/publications/2022_-_a_-_tocs_-_xpc.pdf) · [Matched BlackParrot implementation reports](sel4/results/asidtag-r3-area/README.md)

The architectural question is how much an existing bank of resident thread registers contributes when the kernel lends it to an isolated service. On the routed FPGA, protected invocation adds 2,378 LUTs (5.24%) and 2,641 registers (12.0%) over the core that already has context banks. Both routes use 88 block RAM tiles. The additional resources cover the protected implementation as a whole. [Paired area reports](sel4/results/asidtag-r3-area/paired-area.json)

In the accepted B+tree guest, each successful seL4 Call or ReplyRecv fastpath saves 31 integer registers and reloads 29. A steady-state pair therefore executes 120 integer-register frame accesses addressing 960 bytes in total. The resident hardware transfer instead selects a register bank and installs nine positions on call and six on return. In [two instrumented FPGA boots](sel4/results/kvapp-register-liveness/kernel-fastpath/counters), all 256 Calls and 256 ReplyRecv operations in the fastest ordinary IPC comparison completed on the fastpath. The protected comparison entered neither IPC routine. These structural counts identify work that differs between paths. In a separate same-image sensitivity test, repeating 116 warm register-frame accesses per IPC round trip added 171 cycles per complete request (3.68% median across 12 neighboring pairs). The sensitivity test preserves the original register traffic and its first-touch cost; it cannot measure the bank-only speedup. [Paired frame-traffic experiment](sel4/results/kvapp-register-liveness/kernel-fastpath/repeat) [Binary verification and RTL](sel4/results/kvapp-register-liveness/kernel-fastpath)

In the B+tree loop, explicitly saving and restoring eight live caller registers added a median 16.55 cycles per lookup, or 1.45% of complete request processing across three boots. Both arms retained hardware register banks and used the same protected transfer. The experiment measures the incremental cost of warm caller spills. Inspection of the linked server confirms that each lookup starts afresh at the fixed entry and keeps the index in private memory. This workload has no live server traversal in registers between requests. [Linked server analysis](sel4/results/kvapp-register-liveness/README.md#what-the-measured-server-keeps-between-calls) A separate bare-metal range scan measured a live server cursor: retaining its leaf pointer and position in registers saved eight median cycles per key across three boots (509 to 501). That comparison covers the specific two-field cursor. Service replacement and an equally isolated alternative transfer mechanism remain unmeasured. [Cursor experiment](sel4/results/stateful-cursor-fpga) With both cursor handlers using exactly the same hardware resume path, register storage saved two median cycles per complete key (538 to 536) across three FPGA boots. When the traversal advanced to another leaf, it saved five median handler cycles. The eight-cycle result also changes entry semantics. [Same-resume control](sel4/results/stateful-cursor-fpga/equal-resume) The application speedups above therefore belong to the combined hardware and runtime. [Register analysis and paired measurements](sel4/results/kvapp-register-liveness/README.md)

The in-memory lwIP echo traces give an observed amortization window for an already-created worker. For each of six paired sequences per payload, sum packet cycles through prefix k starting with the first packet, and charge that sequence's full bind and unbind costs to hardware. The first prefix after which hardware stays ahead through packet 33 ranges from 3–5 packets at 64 bytes, 4–6 at 512 bytes and 5–6 at 1,400 bytes. This models stopping at each prefix using teardown measured at packet 33. The traces use one service and exclude process construction, NIC and wire time. They quantify the cost of binding reuse; they leave alternating-service behavior and its register-preservation cost open. [All 594 paired prefixes](sel4/results/network-binding-prefixes.csv) · [Reproduction script](scripts/sel4/network_binding_prefixes.py)

## Linux scheduling decomposition and hardware groups

The October 3 physical measurements separate three costs that must not be
reported as one context-switch number. A same-address-space Linux handoff takes
median 5,496--5,595 cycles. A `sched_yield` with no runnable peer already takes
3,357 cycles, while selecting, switching to, and returning from the peer adds
about 2,139--2,238 cycles. The same FPGA executes a direct U-mode hardware
handoff in 5.109 resident or 9.160 nonresident cycles. These direct numbers are
mechanism throughput under Linux, not Linux scheduler latency.

Cold-cache resume is an additional cost. The current probes measure about
5,580 cycles beyond a hot resume for the selected data footprint, about 6,610
for the selected instruction footprint, and about 11,800 when both are cold.
Prefetching can reduce this refill tail, but it does not remove the thousands of
instructions executed by the Linux scheduling path. Conversely, replacing the
scheduler does not by itself make a cold target's cache lines ready.

The implementable paper direction is a hardware-scheduled context group. Linux
schedules and protects the group as one task. Cooperating software contexts in
that group share its address space and privilege state, keep their private
architectural register images in the existing context storage, and publish a
ready bitmap. A U-mode instruction either names the next ready context or asks
hardware to select one. Blocking system calls, page faults, signals, accounting,
debugging, and scheduling between protection groups still enter Linux. The
first software experiment can implement this as hardware fibers inside one
Linux process, with a futex fallback only when no local context is runnable.

The ready-bitmap step now has a measured physical mechanism cost rather than
only a projection. A one-ready-peer `amoswap.d.aqrl; ctz; csrw` mailbox takes
14.06 resident or 18.04 nonresident cycles on the exact routed FPGA image. It
is useful for 1:1 handoff, but replacing the whole word does not preserve other
runnable threads. The paper-safe general selector uses LR/SC to clear only the
lowest selected bit, add the source context, and preserve a third runnable
spectator. It passes at 17.03 resident and 22.03 nonresident cycles, versus
17.04/22.05 in simulation, with zero SC retries across all measured samples.
This remains inside the 15--25-cycle group-decision budget without new
scheduler hardware. Its 11.91--12.87-cycle overhead above direct dispatch is
the opportunity for a fused select-and-switch instruction; its five-cycle
resident/nonresident gap is the opportunity for another resident register bank
(`logs/linux-atomic-fence-cost-20261003/`).

Lowest-bit selection can starve a repeatedly runnable higher-numbered context,
so a fair three-context variant rotates the bitmap past the source before
`ctz`. The exact physical `0 -> 1 -> 3 -> 0` schedule measures 26.59 cycles per
handoff versus 26.60 in simulation, completes 128 turns in each peer per
sample, and has zero SC retries. Fair policy is therefore 4.56 cycles above the
closest 22.03-cycle fixed-priority result and 1.59 cycles above the projected
25-cycle budget. At 18 MHz it is still 206.7--210.4 times smaller than the
measured Linux handoff. A fused instruction is optional for a practical first
prototype but compelling if fairness must remain below 25 cycles.

The first integrated Linux-process request run does not yet support an
end-to-end speedup claim. Direct hardware-demand handoffs complete, but the
unprimed `prefetch.r; switch; load` mode stalls on its first measured run after
all warmups pass. Reduced physical controls pass through 64 iterations and
stall at 256; a full fence does not repair the matched case, while eight demand
reads before launch make one 256-iteration run pass. Four launch reads per
context allow four full prefetch invocations including warmup, but the fifth
stalls. The completed subset is about 1.10x faster than the Linux-thread
median, but sample counts differ and no speedup is accepted. This localizes the
next gate to sustained cold hint/cache lifecycle across hardware handoffs, not
ready-context selection or Linux ABI width
(`logs/linux-hardware-group-request-20261003/`).

A repeated-launch minimal simulation rejects the simplest accumulation model.
Six cold-displaced launches of 256 requests per resident context all pass. The
closed trace records 3,072 hints, 6,144 returned 8-byte beats, 3,072 useful
side-buffer hits, zero UCE drops, and zero residual side-buffer or UCE valid
entries at every launch boundary. Epochs five and six are therefore clean in
the physical-address core model. This made repeated translated handoff the next
isolating experiment
(`logs/prefetch-handoff-lifecycle-20261003/`).

The translated follow-up also passes six launches with explicit 4 KiB mappings
for eight request and sixteen displacement pages. Each epoch executes 512
logical hints, but only 334 (65.23%) produce a detached completion and useful
side-buffer hit under DTLB/cache pressure. Translation-stage retry counts and
miss attempts stabilize after the first epoch; UCE drops remain zero, maximum
detached occupancy is one, and all side-buffer/UCE state drains between every
launch. Sv39 alone is therefore not the physical stall trigger. The remaining
isolating target is the full L2/memory path and then the physical DDR/Linux
environment (`logs/umode-prefetch-handoff-lifecycle-20261003/`).

This first experiment implements only the local scheduling slice of the HotOS
proposal. The proposal additionally defines runnable, waiting, and disabled
hardware-thread states; `monitor`/`mwait` wakeup from memory or device writes;
start/stop and remote-register operations; virtual-to-physical thread mapping;
and a permission table for cross-thread control. The current CSR interface can
name and seed cooperating contexts, but it does not yet provide those lifecycle,
notification, virtualization, or protection semantics. A same-process hardware
fiber result can validate the performance premise before adding that broader
OS/ISA contract, but it cannot by itself claim the complete proposal.

This makes the defensible redundancy claim narrower than eliminating every OS
context switch: frequent cooperative handoffs within one protection group no
longer require a Linux scheduler round trip. It also gives an explicit
application model. For useful work `W`, measured Linux overhead `S`, measured
cold tail `C`, local hardware selection cost `H`, and residual cold tail `R`,
the comparison is `(W + S + C) / (W + H + R)`.

The matched 192-line post-resume probe shows why component and end-to-end
speedups differ. Completed replay reduces its application work window from
8,441 to 1,388.5 cycles, or 6.08x, but the run still pays about 11.37k cycles
to resume through Linux. The combined interval therefore changes from about
19.81k to 12.76k cycles, only 1.55x. Combining the replayed application window
with the separately measured 5.55k hot Linux floor projects about 6.94k cycles,
or 2.85x. Replacing that floor with a projected 20-cycle local group decision
would instead give about 1.41k cycles and a 14.1x upper-bound opportunity.
That last number requires the replay traffic to finish off the critical path;
the existing probe completes replay before its timestamp and does not establish
an integrated 14.1x result.

## Reference benchmark review

[context-switches](https://github.com/connoryang1/context-switches) has a proposal
on `main` (`4235881377f8d4a8f5154abbcacc9b0844375ec5`). The implementation is on
[`initial-benchmarking`](https://github.com/connoryang1/context-switches/tree/63e20a461a5d6bd3e689d0db78bebc6a1ff4a9cf/benchmarking)
(`63e20a461a5d6bd3e689d0db78bebc6a1ff4a9cf`):

| Mode | Implemented work | What to carry forward |
| --- | --- | --- |
| `baseline.cpp` | OS threads perform strided subsets of random loads with a dependency chain | Same deterministic access stream and checksum |
| `ideal.cpp` | One thread batches prefetches followed by loads | A batching comparison to show available memory overlap |
| `coroutines.cpp` | Workers prefetch, suspend, and resume through a software queue | A matched software handoff baseline |

The structure is useful, but its example speedups are not BlackParrot results.
The baseline pins workers to CPU 1 and times thread creation/join; the other
modes have different setup/timing boundaries and do not use that pinning helper.
There is no forced scheduler handoff per load. Therefore the difference does not
isolate context-switch cost. The x86 `_mm_prefetch` instructions also cannot be
ported directly to the current RISC-V implementation.

Use bounded worker counts: the reference coroutine queue has 256 entries, while
its Makefile sweeps up to 4096 workers. The throttler resumes only one suspended
worker before admitting another, which need not free a slot; that sweep is not
a reliable capacity model. The ideal loop also needs explicit batch/tail bounds
when the number of lookups is smaller than the batch. These are review findings,
not changes to the reference repository.

## First gate: finish context-switch qualification

Context switching is already integrated into BlackParrot. Before adding an
application benchmark, qualify resident CSR initialization and fetch/replay
ownership while preserving nonresident translated handoff and register-target
regressions. This gate passed local regressions and September 8 FPGA/Linux
shell acceptance on RTL `aad56bd92`, including resident/nonresident rings,
target syscalls, private registers, usable shell return, and clean poweroff. The
[checkout guide](CURRENT_CHECKOUT.md) records current revisions and the remaining
production-readiness gaps, including lifecycle, FP state, and isolation.

## Second gate: demonstrate actual memory overlap

The earlier arithmetic tests qualify a mechanism only. Their peer performs arithmetic,
not another random load, so they do not implement the reference workload or
establish a speedup for independent requests. The independent-request experiment
and its separate acceptance evidence are described below.

The September 8 load-ahead experiment establishes overlap with a pending full-line
refill. `bp_load_ahead()` in `software/include/bp_load_ahead.h` emits an ordinary
faulting `lbu x0` to valid cacheable data; it is not a nonfaulting prefetch hint.
The deployed baseline unicore Dcache enables hit-under-miss (`features_p=0x1f5`), retains one
outstanding blocking miss, and can continue integer work and resident switching.
Nonresident handoffs still drain outstanding memory activity.

In the controlled simulator test, each of eight cold lines per mode returns its
critical data beat 11 BE cycles after request acceptance and completes the full
refill at +53. Useful peer arithmetic retires at +17 for delayed `ld a5`, or +16
for `lbu x0` followed by a resident switch. Both overlap outstanding full-line
fills, but neither hides critical-word latency in this simulator configuration.
The streaming analyzer distinguishes these boundaries; correctness PASS alone
does not establish either timing claim.

The matched 16-line benchmark gives the following raw totals, including loop and
switch overhead. Each mode consumes identical values and performs 64 additions
per line; ahead modes additionally execute the discarded load. Separate arrays
provide cold first-touch data, and setup/checks/output are untimed.

| Schedule | Simulator cycles | FPGA cycles |
| --- | ---: | ---: |
| Serial demand load then computation | 1,357 | 1,675 |
| Same-context load-ahead then computation | 1,173 | 1,173 |
| Resident computation then demand load | 1,561 | 1,882 |
| Load-ahead, resident computation, demand load | 1,465 | 1,465 |

On FPGA, resident load-ahead reduces cycles by 12.5% versus serial and 22.2%
versus the resident control in this run. Same-context load-ahead is faster still.
The simulator resident load-ahead case remains slower than serial. These are
one small fixed-order first-touch series per platform, not statistical estimates
or a hardware-context advantage over an optimized single-context schedule.
The board and simulator use different startup ELFs, so cross-platform totals
are not identical-binary regression comparisons. The accepted RTL is unchanged.
Full-trace checks find exactly one cold miss for each of all 16 measured lines
in every simulator mode. Same-context load-ahead retires useful arithmetic at
+5 cycles, before the critical beat, for all 16 requests; resident load-ahead
does so at +17 (15 requests) or +21 (the first), after critical but before full
completion. In the resident control, peer work during a pending fill belongs to
the next loop iteration, not to a prefetch of its upcoming demand.
Both new programs pass simulator and FPGA checks; exact sources, hashes, closed
traces/transcripts, and timing analysis are retained in
`logs/resident-cache-overlap-20260908/`.

That baseline does not support multiple simultaneous cold misses. The new
nonfaulting hint path adds separate request slots; ownership, backpressure,
translation/fault handling, and refill completion are acceptance gates. The
original `bp_load_ahead` helper remains unsafe for arbitrary addresses.

## Matched application experiment

The workload models independent requests assigned to a thread pool on one
logical CPU. Each request consumes one random memory load; repeat requests to
obtain stable timing. Each worker owns its request address and result. Do not
pad the request with arithmetic or let one worker prefetch another's addresses
in the threaded cases. The batched case deliberately relaxes that constraint
to represent the ideal scheduling opportunity described in the proposal.

| Case | Required schedule | Purpose |
| --- | --- | --- |
| OS-thread baseline | `n` Linux threads pinned to one CPU, each consuming its own random loads without prefetch or explicit per-request yield | Original independent-request baseline |
| Batched ideal | One thread issues 10 prefetches, then consumes those same 10 loads | Original batching reference, assuming all request addresses are available together |
| Cheap-context candidate | Each worker prefetches its own address, yields to the next worker, and consumes that load when resumed | Test whether cheap handoffs recover the batching benefit |

For the candidate, the initial round is `A: prefetch(A) -> yield`, then
`B: prefetch(B) -> yield`, continuing through the workers. On resumption each
worker consumes its pending load, obtains its next request, prefetches it, and
yields again. Prime and drain the ring explicitly; count only completed useful
loads in throughput. No worker issues multiple requests ahead to create hidden
batching within a thread.

A cache miss in the baseline stalls the running logical CPU; it does not itself
invoke the Linux scheduler. Do not add a forced handoff after every baseline
load. Add separate software cooperative prefetch/yield/load and matched
no-prefetch handoff controls to distinguish scheduler cost from memory benefit;
neither replaces the original OS-thread baseline. A claimed round-robin control
must enforce and verify that order rather than assume `sched_yield()` provides it.

The accepted FPGA has two resident banks and four logical contexts. Start the
hardware candidate with two resident workers and compare it with two OS threads
and batch size two. Retain the original 10-thread/batch-10 reference separately;
do not compare different worker counts as a matched hardware speedup or label
ten software workers as ten resident hardware contexts. Four logical workers
exercise nonresident switches, which currently drain memory activity, and must
be reported separately.

On the deployed baseline RTL, `lbu x0` uses the ordinary load path and the cache has only one
outstanding blocking miss. The batched instruction schedule is therefore a
comparison to measure, not evidence that ten cold fetches run concurrently.
Trace whether B's request is accepted before A's critical data and full refill
complete, and whether a second miss serializes progress. `mt_request_interleave_benchmark` measures this baseline boundary; the
arithmetic-overlap result does not answer it. Its new
`mt_prefetch_interleave_benchmark` variant substitutes the dedicated hint while
retaining the same request streams and correctness checks.

Use the same data values, deterministic per-worker random request streams,
total request counts, and expected checksums across matched cases. Keep one
request outstanding per worker and preserve the per-worker consume-before-next
request dependency. Allocate, seed, create workers, and warm code outside
steady-state timing; use a common start/completion boundary, and account for
ring priming and draining consistently. Report setup and cold-start separately.
Sweep working sets across cache capacity, repeat independent datasets, and
rotate mode order. Random addresses alone do not prove cold misses: verify
cache behavior and document the cache-state preparation used for each sample.

Report raw core-wide `0xCC0` cycles, cycles/request, throughput, sample spread,
and checksum correctness. Pair these with waveform request/refill overlap,
architectural redirect-to-useful-work cycles, and instruction/data cache tails.
Keep FPGA area/timing cost and exact binary/RTL identities with the results.
A speedup must survive these matched controls; the existing 5.10/11.12 FPGA
cycles/switch are a mechanism measurement, not an application-speedup claim.

## Independent-request mechanism result

The September 8 two-resident test passes on the accepted FPGA RTL and a clean
traced simulator, with a known-good resident smoke also passing. Each mode
consumes the same 64 shuffled, first-touch lines without arithmetic padding.
Three disjoint data replicas rotate execution order; each worker's 32-load
count, checksum, and the final peer completion are checked. The OS-thread
comparison remains a separate Linux acceptance gate using matched runtime data.

| Schedule | Simulator cycles, three samples | FPGA cycles, three samples |
| --- | --- | --- |
| Resident no-prefetch handoff control | 3642, 4782, 3642 | 3163, 3563, 3163 |
| Single-context batch2 | 4037, 4037, 4145 | 3089, 3077, 3129 |
| Resident load-ahead/yield/load | 4145, 4309, 4145 | 3110, 3179, 3109 |

These are complete schedule costs, including 66 ring switches and final peer
publication in resident modes; batch2 publishes results after timing. The
three samples show cache-state sensitivity, and do not establish a broad
application speedup. Board and simulator startup ELFs differ.

The accepted trace checks all 768 cold misses across warmup and measured
pages, including each worker's exact request order and 64 distinct lines per
page. All 756 within-page pairs serialize: the next miss is admitted at least
four BE cycles after the previous full refill completes. Peer prefetch
instructions can dispatch during an outstanding fill, but independent cold
misses do not overlap. Dispatch order also differs from memory admission order;
this evidence alone does not establish a dropped-prefetch or replay root cause.

This identifies miss admission as a limit on the proposed overlap. A cheaper
prefetch instruction alone would not establish support for multiple outstanding
fetches. Any follow-up design must address request capacity and ownership as well
as issue overhead. Exact sources, binaries, closed traces, per-request analysis,
and board transcripts are in `logs/independent-requests-20260908/`.


## Nonfaulting prefetch implementation and first simulation result

The `feat/nonblocking-prefetch` implementation adds standard `prefetch.r` decode
and two outstanding physical hint slots in the UCE. Hints warm L2 through an
8-byte cached read; an L2 miss fetches the full 64-byte line. Their replies
never install L1 state or complete an architectural load. Unavailable or denied
translations and unavailable request capacity drop the hint. The ordinary L1
demand path remains blocking. The two-bank configuration preserves the 4 KiB
L2 capacity; same-bank misses still serialize.

The full-system simulator uses an optional four-entry AXI read queue with
40-cycle service latency from each accepted address and ordered responses.
This is controlled memory latency, not a model of physical DDR performance.
The instruction/data correctness, resident smoke, U-mode Sv39 hint permission,
and independent-request tests pass. Standalone UCE tests cover capacity,
backpressure, coalescing, response ownership, same-line demand waits, and credit
drain; malformed responses are rejected.

The same 64-load request schedule gives the following raw totals. The mode order
rotates across three disjoint measured datasets, after an untimed warmup.

| Schedule | Full-system cycles, three samples |
| --- | --- |
| Resident no-prefetch handoff control | 5079, 6022, 5079 |
| Single-context batch2 with `prefetch.r` | 4059, 4059, 4221 |
| Resident `prefetch.r` / yield / load | 4933, 5143, 4933 |

Waveform evidence qualifies each dataset separately. Each page has 64 ordinary
L1 reads with the expected unique lines and per-worker order. Batch2 issues
paired hints one cycle apart; its 18 opposite-bank pairs per dataset each admit
the second AXI read before the first read returns data. Maximum outstanding
data reads is two. This establishes concurrent requests through L2 and AXI.

The resident schedule has no overlapping data/data AXI reads in this run.
Its median successive hint issue gap is 76 cycles, versus a median 60-cycle
hint response lifetime. The first measured pair overlaps at the UCE but uses
the same bank (lines 23 and 25), so its backing reads serialize. This schedule
therefore does not yet demonstrate the intended sustained worker-to-worker
memory overlap. The cycle reduction against its handoff control alone does
not establish that mechanism. Best-effort hints also need not all be accepted:
one dataset allocates 61 of 64 hints, while all useful loads complete correctly.

Evidence is retained in `logs/nonblocking-prefetch-20260908/full-requests/`,
including exact ELF/NBF, closed FST, transaction-aware reports, page summaries,
and source hashes. Region and transaction-lifetime correlation exclude loader
and unrelated instruction reads; aggregate AXI overlap alone is insufficient.
At this initial checkpoint, the remaining work was to localize the resident
schedule's issue gap, then qualify the FPGA image and Linux OS-thread comparison. The prior
FPGA results above remain tied to their original deployed RTL.

### Removing the L2 response bottleneck

The first implementation's shared response metadata FIFO selected a pending
prefetch's bank even while the other bank had a ready demand. In the retained
window, the context switch reaches the peer's load in two BE cycles; the ready
demand then remains unacknowledged for 47 L2 edge opportunities. This is a
response-ordering delay, not the context switch's intrinsic cost.

RTL `070ae616a` keeps headers per bank, preserves global ordinary response order,
and lets ready responses pass pending hints. A selected packet remains locked
through its last accepted beat, including silent store acknowledgements and
backpressure. The isolated controller regression reproduces and rejects the old
behavior, and checks ordinary/same-bank ordering, eight-beat reads and writes,
store response collapse, AMO, capacity, initialization, and uncached draining.

The clean full-system run uses the named FPGA configuration with the same
parameters and the **identical ELF and NBF** as the first implementation.

| Schedule | Cycles, three measured samples |
| --- | --- |
| Resident no-prefetch handoff control | 5079, 6022, 5079 |
| Single-context batch2 with `prefetch.r` | 4059, 4059, 4221 |
| Resident `prefetch.r` / yield / load | 3867, 4100, 3867 |

Each measured resident page now has 12 cold-data prefetch pairs whose second
AXI address is accepted before the first read returns data; all use different
banks, and maximum outstanding data reads is two. Batch2 retains 18 pairs per
page, and the control remains serialized. All 64 useful loads per page retain
the expected unique lines and worker order. The previously blocked demand's
first-response latency falls from 55 to 8 UCE cycles; median successive hint
issue spacing falls from 76 to 55 cycles.

The median resident total is 23.9% below the matched handoff control and 21.6%
below the prior controller. These three controlled simulator samples establish
memory overlap in the proposed resident schedule; they do not establish a Linux
thread-pool or physical DDR speedup. Same-bank requests still serialize and
hints remain best effort. Exact identities, per-page transactions and comparison
reports are in `logs/nonblocking-prefetch-20260908/l2-unblocked/`.

The synthesis-corrected endpoint is RTL `f7eedd955`, pinned by top `fd5a7872`.
Vivado required moving the bank-select declaration before its generated uses;
the first route was canceled after implicit undriven nets were detected. An
isolated old/fixed synthesis comparison reproduces and eliminates those warnings,
and the corrected clean simulator benchmark and smoke retain identical totals.
This is a declaration-order correction, with no protocol logic change.


### Physical FPGA qualification

The exact `fd5a7872` / `f7eedd955` endpoint passes routed PYNQ-Z2 fit and six
bare-metal correctness gates. It uses 51,334 LUTs (96.49%) and 81 BRAM tiles,
with WNS +2.905 ns, TNS 0, WHS +0.020 ns, and THS 0. This leaves 1,866 LUTs
for expansion; the cache remains 4 KiB in total.

The matching board benchmark measures 64 useful loads per sample:

| Schedule | Cycles, three measured samples | Median |
| --- | --- | --- |
| Resident no-prefetch handoff control | 3164, 3541, 3161 | 3164 |
| Single-context batch2 with `prefetch.r` | 2688, 2688, 2757 | 2688 |
| Resident `prefetch.r` / yield / load | 2398, 2495, 2388 | 2398 |

Resident prefetch uses 24.2% fewer cycles than its matched control in this run.
Its median is also 10.8% below batch2 for this particular schedule and sample
size; that does not establish superiority over batching in general. The runner
replays its transcript, so the six displayed rows represent three samples,
not six. The board ELF uses FPGA startup code and differs from the simulator
ELF; comparisons above stay within each platform. Source, binary, and log
checks are in `logs/nonblocking-prefetch-20260908/board-prefetch/benchmark-summary.json`.

The physical board establishes correctness and cycle measurements. The final
simulator trace separately establishes overlapping cold-data transactions;
there is no physical AXI waveform capture in this result. The unchanged Linux
shell resident/nonresident benchmark also passes on the new image, with the
same 5.10546875 / 11.14453125 median cycles per switch and clean process exit,
usable shell, and poweroff. These checks do not qualify the Linux request-pool
benchmark: its second resident launch remains unresolved on the feature branch.
The next application gate is that lifecycle fix, followed by the pinned
OS-thread baseline, matched two-worker candidate, and batch-ten reference.

## Ten logical workers on two resident banks

The simulator now has a direct ten-worker experiment using `NUM_THREADS=2` and
`NUM_CONTEXTS=10`. Each logical worker owns one cold cache line. Demand mode
yields without a hint; candidate mode issues `prefetch.r`, yields, and consumes
the line after resumption. The batched mode issues ten prefetches and then ten
loads. Each schedule runs from a fresh boot because context state is not
reclaimed between independent launches.

The current high-latency control uses the full BlackParrot Zynq top and the
simulation-only pipelined AXI model with 200-cycle reads and ten queue entries.
A dedicated prefetch transport bypasses the blocking L2 DMA path and turns each
64-byte hint into one eight-beat, 64-bit AXI burst with a nonzero transaction
ID. Ordinary instruction, demand, context-state, and write traffic remains on
the existing path with AXI ID zero. The address arbiter locks its selected
source under backpressure, demand has priority between transfers, and the
prefetch bridge reassembles interleaved read beats independently for ten IDs.

The earlier separately compiled full-top results were:

| Schedule | Cycles |
| --- | ---: |
| Ten-worker demand | `0x0acb` (2,763) |
| Ten-worker prefetch/yield/load | `0x040e` (1,038) |
| Single-thread batched reference | `0x0406` (1,030) |
| Two-ring switch-only control | `0x01d8` (472) |

Those rows establish a 2.662x candidate speedup over the demand ring, but the
1,030-cycle batch is only a functional reference. It is not used for the
distance-from-ideal result below.

The raw candidate is eight cycles, or 0.777%, slower than the separately
compiled single-thread reference, but that number is not a qualified
distance-from-ideal result. A waveform audit found that the batched timer begins
about 450 cycles before its first hint while ordinary and cold instruction
refills complete. The ring reaches its first hint about 12 cycles after its
timer begins because its untimed context seeding and result clearing leave a
different front-end state. The roughly 438-cycle startup skew nearly cancels
the 472-cycle switch-only control. The batched run also admits its first hint
before the remaining nine, whereas the candidate admits all ten before the
first response. Subtracting the switch-only row from either data row therefore
does not repair the comparison.

The corrected experiment implements those requirements in one executable. A
runtime word, patched after NBF load and before core release, selects the one
measured mode without changing the ELF or NBF. Every run first executes all
four dummy schedules in a fixed order on a separate warm-data page, then seeds
the same context state, clears the same result storage, drains traffic, and
uses explicit BEGIN/END markers around the measured operation. These MMIO
writes are posted, so host receipt times are not synchronous timer boundaries.
The trace window uses the exact committed `0xCC0` start/end PCs, requires four
complete warmup windows followed by the measured fifth window, and checks
agreement with the printed cycle count. Checks are outside the measured
interval for every mode.

The accepted matched minimal-top results with 200-cycle reads are:

| Schedule | Cycles | Issue span | Checks |
| --- | ---: | ---: | --- |
| Ten-worker demand | 32,661 | n/a | pass |
| Ten-worker prefetch/yield/load | 3,645 | 136 | pass |
| Single-thread matched batch | 724 | 36 | pass |
| Two-ring switch-only control | 289 | n/a | pass |

Thus the worker schedule is `32,661 / 3,645 = 8.960x` faster than demand and
`(3,645 - 724) / 724 = 403.453%` slower than the fair batched reference.
The switch-only control is not subtracted. Batch and worker both accept all ten
UCE requests and all ten nonzero-ID AXI reads before the first response, and
both peak at ten outstanding; the worker nevertheless needs 136 cycles to
issue them versus 36 for batch. This 100-cycle issue difference is a measured
implementation gap under common AXI capacity and arbitration.

The earlier `35,893 / 6,877 / 3,955 / 3,521` sweep is retained only as
rejected diagnostic evidence. Its timing window crossed a cold instruction
refill at BEGIN, so it cannot be used as a matched result. The accepted trace
uses the committed start/end counter PCs, has zero outstanding UCE or AXI work
at BEGIN, and agrees with the printed 3,645-cycle interval.

Earlier million-cycle rows were invalid benchmark output. The inline-assembly
call did not declare the RISC-V call-clobbered registers, so the shared worker's
`li t1, 1` overwrote the start timestamp held in `t1`; the printed result was
effectively the absolute end cycle. The corrected source makes an ABI-visible
call and the disassembly keeps the timestamp in callee-saved `s2`.

The worker bodies are seeded with per-context data/result pointers, so the timed
body contains no address arithmetic. The UCE accepts hints while its demand FSM
waits, preserves detached credits across handoff, waits for the dcache's matching
replacement metadata before issue, and drops duplicate same-line hints. The
full-top bypass keeps these detached fills out of the L2 path that previously
serialized their external requests.

For attribution, runtime `BENCH_MODE=3` runs the same two complete ten-context
rings with data operations removed. The matched minimal-top control passes in
289 cycles; the older separately compiled full-top control was 472 cycles.

The accepted worker trace passes the transaction gate with all ten hints
complete. It reaches ten simultaneously reserved UCE slots and ten outstanding
AXI reads; all ten requests are accepted before the first response, and AXI IDs
1 through 10 all appear. AXI acceptance proves outstanding requests, not
parallel DRAM-bank service. Exact event boundaries, run-specific
AXI relocation bases, hashes, and artifacts are retained in
[`logs/matched-prefetch-20260919`](logs/matched-prefetch-20260919/README.md).

All workers execute one shared 64-byte-aligned body, with private data/result
pointers and next-context IDs seeded in registers. This removes ten cold worker
instruction lines from the experiment while retaining ten independent logical
contexts, including eight nonresident contexts. Result bookkeeping is placed in
different L1 sets from the ten measured lines.

The UCE capacity is a configuration parameter rather than a hardcoded ten-entry
override. The ten-worker simulator explicitly requests ten entries and retains
the results above. The first PYNQ-Z2 endpoint used four entries: isolated
job `20260918T041813Z-e66721e2` routes at 51,791/53,200 LUTs (97.35%) with WNS
+2.178 ns, TNS 0, WHS +0.035 ns, and THS 0. Direct response-ID decoding removes
the ten-way response-address CAM while simulation assertions retain address and
live-slot checks. A default-flow ten-entry endpoint still failed placement at
54,081 LUTs and 11,535 required slices versus 11,333 available.

A named Vivado area flow resolves that capacity limit. Fit-only job
`20260918T055255Z-bcf24d47` routes ten entries with four logical contexts at
46,033 LUTs (86.53%). The exact experiment endpoint then expands the same static
configuration to two resident banks and ten logical contexts. Job
`20260918T064050Z-9e4b021d`, top `9e4b021d` and RTL `cc8297dec`, routes it at
48,645/53,200 LUTs (91.44%), 28,029 registers, 83.5 BRAM tiles, and 11 DSPs.
Final WNS/TNS are +0.251 ns/0 and WHS/THS are +0.023 ns/0. The verified package
SHA-256 is
`5b30e21e92d7693133c3e65e2e53721dc40dc1ea2d65faa7f94c1c07245f8b84`; its
bitstream SHA-256 is
`b7e05606979f79c0bf759c3a69fd10705d13ec026d85e2d2e621c643f0555a47`.
The exact benchmark NBF, SHA-256
`56878463ea4e8d3d217e5a26712b47add85d4ded9cdea9770231c86ef4adef28`, passes
the full-system simulator on that static configuration. The image has not been
board-qualified. It predates the current full-top ten-ID transport and is the
fit baseline for route job `20260918T081302Z-154554ae`. That candidate routes
at 49,197/53,200 LUTs (92.48%), 28,065 registers, 83.5 BRAM tiles, and 11 DSPs,
with final WNS/TNS +0.755 ns/0 and WHS/THS +0.037 ns/0. Bitstream DRC reports
zero errors. The verified package SHA-256 is
`65ce394e07a5d176ccc1c94bb767d396c265f8920fec45a66bbb377a2a1d0316` and the
bitstream SHA-256 is
`58d8dc8b945d6db67fc3eb666f3183a3b4670d007e94e1714204802416c46082`.
The current simulation trace establishes downstream concurrency in the real
full top, and the route establishes FPGA capacity and timing. Physical-board
qualification remains.

A prior minimal-top capacity experiment quantified the queue-depth compromise
on the same ten-worker, 200-cycle workload:

| Prefetch entries | Demand cycles | Prefetch/yield/load cycles | Speedup | Cycle reduction |
| ---: | ---: | ---: | ---: | ---: |
| 4 (first routed PYNQ-Z2 capacity) | 35,856 | 32,624 | 1.099x | 9.014% |
| 10 (original experiment) | 35,856 | 10,083 | 3.556x | 71.879% |

All ten workers issue once before any worker consumes. Because hints are
nonblocking, a full four-entry table drops the remaining six hints rather than
stalling the issuing contexts; their later demand loads therefore still miss.
The four-entry result demonstrates a measurable benefit, but it cannot reproduce
the batch-of-ten overlap without enough capacity for all ten outstanding lines.
The current ten-entry candidate removes both that queue limit and the serialized
full-top transport, and it passes routed fit and timing. The hash-identified
benchmark on the physical board is the remaining experiment gate.
