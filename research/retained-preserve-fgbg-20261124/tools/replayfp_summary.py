#!/usr/bin/env python3
"""Summarize REPLAYFP_ lines of Linux board sessions: per policy and on/off,
median per-round cycles and per-round miss counts (when present), plus probe
lines. Usage: tools/replayfp_summary.py <session-dir>..."""
import re, sys, statistics as st
for d in sys.argv[1:]:
    print(f"## {d}")
    cur = None; rows = {}; probes = {}; phases = {}
    for l in open(f"{d}/console.log", errors="ignore"):
        if "MISSLOG" in l and "REPLAYFP_" in l: continue  # result line garbled by interleaved miss-log output
        m = re.search(r"REPLAYFP_CONFIG loops=(\d+).*fg_kib=(\d+) bg_kib=(\d+).*policy=(\S+)", l)
        if m:
            th = re.search(r"thrash_kib=(\d+)", l)
            fpc = re.search(r"fp_cap=(\d+)", l)
            pol = m.group(4) + (f"+th{th.group(1)}" if th and th.group(1) != "0" else "") \
                + (f"+fp{fpc.group(1)}" if fpc and fpc.group(1) != "0" else "") \
                + ("+fpx" if "decoy=1" in l else "")
            cur = (pol, m.group(2), m.group(3), int(m.group(1))); continue
        m = re.search(r"REPLAYFP_PHASE (.*)", l)
        if m and cur:
            d_ = dict(kv.split("=", 1) for kv in m.group(1).split() if "=" in kv)
            if "matched" not in d_ or "enabled" not in d_:  # line garbled by interleaved console output
                continue
            n = int(d_["matched"].split("/")[0])
            if n:
                ph = phases.setdefault((cur[0], cur[1], cur[2], d_["enabled"]), {"n": 0})
                ph["n"] += n
                for k in ("wake", "tosw", "sw", "ret", "work"):
                    v = [int(x) for x in d_[k].split("/")]
                    acc = ph.setdefault(k, [0, 0, 0, 0])
                    for i in range(4): acc[i] += v[i] * (n if k != "work" else 1)
                ph["reps"] = ph.get("reps", 0) + 1
                for k in ("busy_drain", "busy_leave"):
                    if k in d_: ph[k] = ph.get(k, 0) + int(d_[k])
            continue
        m = re.search(r"REPLAYFP_(RESULT|PROBE|SOLO) (.*)", l)
        if not m: continue
        d_ = dict(kv.split("=", 1) for kv in m.group(2).split() if "=" in kv)
        if "thrash" in d_:  # +th: whole excludes the per-turn thrash of both sides
            d_["whole"] = str(int(d_["whole"]) - int(d_["thrash"]))
        if m.group(1) == "SOLO":
            print(f"  solo fg_kib={d_['fg_kib']} per_req={d_['per_req']}"); continue
        if m.group(1) == "PROBE":
            probes.setdefault(d_["lines"], []).append(d_); continue
        if not cur or "enabled" not in d_ or "whole" not in d_: continue  # garbled line
        pol = cur[0] + ("+sym" if d_.get("sym") == "1" and "+sym" not in cur[0] else "")
        rows.setdefault((pol, cur[1], cur[2], cur[3], d_["enabled"]), []).append(d_)
    for (p, fk, bk, loops, on), rs in sorted(rows.items()):
        med = lambda k: st.median(int(r[k]) for r in rs) / loops
        s = f"  {p:14} fg{fk:>3} bg{bk:>4} on={on} n={len(rs)} whole {med('whole')/1e3:7.1f}k fg_work {med('fg_work')/1e3:6.1f}k fg_lat {med('fg_latency')/1e3:6.1f}k bg_work {med('bg_work')/1e3:6.1f}k"
        if "lat_dmiss" in rs[0] and any(int(r["lat_dmiss"]) for r in rs):
            s += "  miss/round work i/d/l2 %.0f/%.0f/%.0f lat %.0f/%.0f/%.0f" % tuple(med(k) for k in ("work_imiss","work_dmiss","work_l2miss","lat_imiss","lat_dmiss","lat_l2miss"))
        if "lat_denied" in rs[0]:
            s += "  denied/round fg %.0f bg %.0f sticky %s" % (med("lat_denied"), med("bglat_denied"), max(int(r["sticky"]) for r in rs))
        print(s)
    # Speedup per cell, cold (on=0) vs replay (on=1): e2e whole round, the two requests' own
    # work, and the switch overhead = whole - fg_work - bg_work (Linux path both ways). A part
    # that got >3% slower is flagged so a regression hidden behind a faster total is visible.
    hdr = False
    for (p, fk, bk, loops, on), rs in sorted(rows.items()):
        if on != "0" or (p, fk, bk, loops, "1") not in rows: continue
        def parts(rr):
            m = lambda k: st.median(int(r[k]) for r in rr) / loops
            return (m("whole"), m("fg_work") + m("bg_work"), m("whole") - m("fg_work") - m("bg_work"),
                    m("whole") - m("bg_work"), m("fg_latency"))
        c, n = parts(rs), parts(rows[(p, fk, bk, loops, "1")])
        # net: whole minus the outgoing (bg) request's COLD work in both runs, so the switch,
        # the incoming request, and any slowdown of the outgoing request all count.
        a_cold = c[0] - c[3]
        c, n = c + (c[0] - a_cold,), n + (n[0] - a_cold,)
        if not hdr:
            print("  speedup cold/replay: e2e=whole round, work=fg+bg requests, switch=whole-work (Linux path),"
                  " sw+in=whole-bg_work (both switches + incoming fg request), fg_lat=one switch-in + fg request,"
                  " net=whole - cold bg_work (switches + fg request + any bg request slowdown)"); hdr = True
        bad = [nm for nm, a, b in zip(("e2e", "work", "switch", "sw+in", "fg_lat", "net"), c, n) if b > a * 1.03]
        print(f"  {p:14} fg{fk:>3} bg{bk:>4}  e2e {c[0]/1e3:6.1f}k->{n[0]/1e3:6.1f}k {c[0]/n[0]:5.2f}x  "
              f"work {c[1]/1e3:6.1f}k->{n[1]/1e3:6.1f}k {c[1]/max(n[1],1):5.2f}x  "
              f"switch {c[2]/1e3:6.1f}k->{n[2]/1e3:6.1f}k {c[2]/n[2]:5.2f}x  "
              f"sw+in {c[3]/1e3:6.1f}k->{n[3]/1e3:6.1f}k {c[3]/n[3]:5.2f}x  "
              f"fg_lat {c[4]/1e3:6.1f}k->{n[4]/1e3:6.1f}k {c[4]/n[4]:5.2f}x  "
              f"net {c[5]/1e3:6.1f}k->{n[5]/1e3:6.1f}k {c[5]/n[5]:5.2f}x"
              + (f"  REGRESSION {','.join(bad)}" if bad else ""))
    if phases:
        print("  phases (matched rounds; cycles k / I / D / L2 misses per round): wake=bg futex wake, tosw=rest of bg turn to switch, sw=switch, ret=to fg user, work")
    for (p, fk, bk, on), ph in sorted(phases.items()):
        parts = []
        for k in ("wake", "tosw", "sw", "ret", "work"):
            a = ph[k]; div = ph["n"] if k != "work" else ph["reps"]
            parts.append(f"{k} {a[0]/div/1e3:5.1f}k/{a[1]/div:.0f}/{a[2]/div:.0f}/{a[3]/div:.0f}")
        busy = f"  replay busy after drain {ph['busy_drain']}/{ph['n']}, at fg leave {ph['busy_leave']}/{ph['n']}" if "busy_drain" in ph else ""
        print(f"  {p:14} fg{fk:>3} bg{bk:>4} on={on} n={ph['n']:3}  " + "  ".join(parts) + busy)
    for n, ps in probes.items():
        med = lambda k: st.median(int(p[k]) for p in ps)
        print(f"  probe lines={n} n={len(ps)} cold {med('cold')} replay {med('replay')} (polls {med('polls')}) after {med('after')} warm {med('warm')}  misses cold/replay/after/warm(d) {ps[0]['cold_m']} {ps[0]['replay_m']} {ps[0]['after_m']} {ps[0]['warm_m']}")
