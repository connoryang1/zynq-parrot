#!/usr/bin/env python3
"""Analyze BP_MISS_LOG windows of a Linux board session (image r13+, kernel
k39+, benchmark dyn24+).

Each benchmark cell run arms one window (foreground yield in its
second-to-last round, disarmed after its next request). MISSLOG lines between
two REPLAYFP_RESULT lines belong to the later result's run. Markers split a
window into phases:
  bgturn  (arm .. 0x7f7)  rest of the fg's exit and the background's turn
  wake    (0x7f7 .. 0x7f2) background futex wake up to the fg's wakeup
  tosw    (0x7f2 .. 0x7f3) rest of the background's turn to context_switch
  sw      (0x7f3 .. 0x7f4) context_switch to before __switch_to
  ret     (0x7f4 .. 0x7f5) to the fg's user code
  work    (0x7f5 .. end)   the fg request
Entry: {type[63:60], cycle[59:40], paddr[39:0]}; type 1 I miss, 2 D miss,
3 marker, 4 D replay, 5 I replay (4/5 only on image r13, which did not fit).

Usage: misslog_analyze.py <session-dir> <System.map> [--lines PHASE]
Prints per (policy, enabled) mean counts per phase, and for the phase given
by --lines (default tosw) the lines that miss in replay-on windows more often
than in replay-off windows, kernel code symbolized.
"""
import bisect, collections, re, sys

KBASE_P, KBASE_V = 0x80200000, 0xffffffff80000000
PHASES = ["bgturn", "wake", "tosw", "sw", "ret", "work"]
MARK_NEXT = {0x7f7: "wake", 0x7f2: "tosw", 0x7f3: "sw", 0x7f4: "ret", 0x7f5: "work"}
TYPES = {1: "I", 2: "D", 4: "Drep", 5: "Irep"}


def load_map(path):
    syms = []
    for l in open(path):
        p = l.split()
        if len(p) >= 3 and p[1] in "tTdDbBrR":
            syms.append((int(p[0], 16), p[2], p[1]))
    syms.sort()
    end = next((a for a, n, _ in syms if n == "_end"), syms[-1][0])
    syms = [x for x in syms if x[0] < end and n_ok(x[1])]
    return syms, [s[0] for s in syms]


def n_ok(name):  # skip section/initramfs boundary labels
    return not name.startswith(("__irf_", "__initramfs"))


def sym(syms, keys, paddr):
    if not (KBASE_P <= paddr < KBASE_P + 0x4000000):
        return None
    v = paddr - KBASE_P + KBASE_V
    i = bisect.bisect_right(keys, v) - 1
    if i < 0 or v - keys[i] > 0x10000:  # far from any symbol: initramfs or heap
        return None
    return f"{syms[i][1]}+{v - syms[i][0]:#x}"


def parse(session):
    cur_cfg, pending, windows = None, [], []
    for l in open(f"{session}/console.log", errors="ignore"):
        l = l.replace("\r", "")
        m = re.search(r"REPLAYFP_CONFIG .*fg_kib=(\d+) bg_kib=(\d+).*policy=(\S+)", l)
        if m:
            cur_cfg = (m.group(3), m.group(1), m.group(2)); pending = []; continue
        m = re.search(r"MISSLOG ([0-9a-f]{5}) ([0-9a-f]{16})", l)
        if m:
            pending.append(int(m.group(2), 16)); continue
        m = re.search(r"REPLAYFP_RESULT .*enabled=(\d)", l)
        if m and cur_cfg:
            windows.append((cur_cfg, int(m.group(1)), pending)); pending = []
    return windows


def split(entries):
    ph, out = "bgturn", collections.defaultdict(list)
    for e in entries:
        t, a = e >> 60, e & ((1 << 40) - 1)
        if t == 3:
            ph = MARK_NEXT.get(a, ph); continue
        out[ph].append((t, a & ~63))
    return out


def main():
    session, mapf = sys.argv[1], sys.argv[2]
    focus = sys.argv[sys.argv.index("--lines") + 1] if "--lines" in sys.argv else "tosw"
    syms, keys = load_map(mapf)
    groups = collections.defaultdict(list)
    for cfg, on, ent in parse(session):
        if ent:
            groups[(cfg, on)].append(split(ent))
    print(f"## {session}: windows per cell; mean entries per phase (I/D/Drep/Irep)")
    for (cfg, on), ws in sorted(groups.items()):
        row = []
        for p in PHASES:
            c = collections.Counter(t for w in ws for t, _ in w.get(p, []))
            row.append(f"{p} " + "/".join(f"{c[t] / len(ws):.0f}" for t in (1, 2, 4, 5)))
        print(f"  {cfg[0]:10} fg{cfg[1]:>3} bg{cfg[2]:>4} on={on} n={len(ws)}  " + "  ".join(row))
    # Lines that miss in the focus phase more often with replay on.
    for cfg in sorted({c for c, _ in groups}):
        off, on = groups.get((cfg, 0), []), groups.get((cfg, 1), [])
        if not off or not on:
            continue
        def freq(ws, t):
            c = collections.Counter()
            for w in ws:
                c.update({a for tt, a in w.get(focus, []) if tt == t})
            return {a: n / len(ws) for a, n in c.items()}
        for t, name in ((1, "I"), (2, "D")):
            fo, fn = freq(off, t), freq(on, t)
            extra = sorted(((fn[a] - fo.get(a, 0), a) for a in fn if fn[a] - fo.get(a, 0) >= 0.5), reverse=True)
            print(f"\n### {cfg[0]} fg{cfg[1]} bg{cfg[2]} {focus} {name}: {len(extra)} lines miss more with replay "
                  f"(off mean {sum(fo.values()):.0f}, on mean {sum(fn.values()):.0f})")
            # Replayed D lines of the on windows, for set-conflict comparison.
            # Images r14+ do not log replay installs; then the fg's cold work-phase D misses
            # (replay-off windows) stand in for the replayed lines.
            rep = {a for w in on for p in PHASES for tt, a in w.get(p, []) if tt == 4} or \
                  {a for w in off for tt, a in w.get("work", []) if tt == 2}
            rep_sets = collections.Counter((a >> 6) & 63 for a in rep)
            kinds = collections.Counter()
            for d, a in extra:
                s = sym(syms, keys, a)
                kinds["kernel-image" if s else "other"] += 1
            print(f"    kernel-image {kinds['kernel-image']}  other {kinds['other']}  "
                  f"replayed lines {len(rep)} over {len(rep_sets)} L1 sets; extra lines in replayed sets "
                  f"{sum(1 for _, a in extra if ((a >> 6) & 63) in rep_sets)}/{len(extra)}")
            for d, a in extra[:25]:
                print(f"    +{d:.2f} {a:#012x} {sym(syms, keys, a) or ''}")


if __name__ == "__main__":
    main()
