#!/usr/bin/env python3
"""Count per-repeat learning outliers in board console logs.

Each benchmark repeat forks fresh tasks and relearns its footprint, so an
enabled half-round whose work phase is far above the median of the same
case (same REPLAYFP_CONFIG) means the hardware recorder missed part of the
footprint. Outlier: work > 2x the case median and > median + 2000 cycles.
Usage: replayfp_outliers.py <session-dir>...
"""
import re, sys, statistics
tot = bad = 0
for d in sys.argv[1:]:
    cases, cfg = {}, None
    for line in open(f'{d}/console.log', 'rb').read().decode('latin1').replace('\r', '').splitlines():
        c = re.search(r'REPLAYFP_CONFIG .*?fg_kib=(\d+) bg_kib=(\d+) .*?policy=(\S+)', line)
        if c:
            cfg = f'{c.group(1)}/{c.group(2)} {c.group(3)}'
            continue
        m = re.search(r'REPLAYFP_PHASE repeat=(\d+) order=(\d+) enabled=1 .*work=(\d+)/(\d+)', line)
        if m and cfg:
            cases.setdefault(cfg, []).append((int(m.group(3)), f'r{m.group(1)}o{m.group(2)}'))
    for cfg, v in cases.items():
        med = statistics.median(w for w, _ in v)
        out = [f'{t}:{w}' for w, t in v if w > 2 * med and w > med + 2000]
        tot += len(v); bad += len(out)
        print(f'{d} [{cfg}] median={med:.0f} outliers {len(out)}/{len(v)} {" ".join(out)}')
print(f'TOTAL {bad}/{tot}')
