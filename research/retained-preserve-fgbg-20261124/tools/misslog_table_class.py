#!/usr/bin/env python3
"""Classify replay-on I misses per phase (12/12 cells) as in or not in a kernel
code table (TAB env var, default prefix-board-r19-k53-fresh.h), with the median
table position of the in-table misses. Usage: misslog_table_class.py <session>..."""
import sys, re, collections
sys.path.insert(0, 'tools'); import misslog_analyze as M
tab = [int(x, 16) for x in re.findall(r'0x([0-9a-f]+)UL', open(__import__('os').environ.get('TAB','prefix-board-r19-k53-fresh.h')).read())]
pos = {a: i for i, a in enumerate(tab)}
for sess in sys.argv[1:]:
    agg = collections.defaultdict(lambda: [0, 0, 0, []])
    for cfg, on, ent in M.parse(sess):
        if not on or cfg[1] != '12' or 'sym' not in cfg[0] and False: continue
        if not on or cfg[1] != '12': continue
        w = M.split(ent)
        for ph in ('wake', 'tosw', 'sw', 'ret'):
            k = (cfg[0], ph); a = agg[k]; a[0] += 1
            for t, ad in w.get(ph, []):
                if t != 1: continue
                if ad in pos: a[1] += 1; a[3].append(pos[ad])
                else: a[2] += 1
    print('==', sess)
    for (pol, ph), (n, intab, notab, ps) in sorted(agg.items()):
        ps.sort(); med = ps[len(ps)//2] if ps else -1
        print(f'  {pol:22s} {ph:5s} windows {n:2d}  I misses/window: in table {intab/n:5.1f} (median table pos {med}), not in table {notab/n:5.1f}')
