"""Mean replay-on I misses per miss-log window, split by phase into kernel-image vs user lines.
Usage: misslog_user_split.py <session-dir> <System.map>"""
import sys, collections; sys.path.insert(0,'tools')
import misslog_analyze as M
syms,keys=M.load_map(sys.argv[2])
agg=collections.defaultdict(lambda: collections.Counter()); n=collections.Counter()
for cfg,on,ent in M.parse(sys.argv[1]):
    if not ent or not on or 'fg 12' not in str(cfg) and '12' not in str(cfg): continue
    key=str(cfg); n[key]+=1; ph='bgturn'
    for e in ent:
        t,a=e>>60,e&((1<<40)-1)
        if t==3: ph=M.MARK_NEXT.get(a,ph); continue
        if t!=1: continue
        s=M.sym(syms,keys,a&~63)
        agg[key][(ph,'kern' if s else 'user')]+=1
for k in agg:
    print(k, 'n=',n[k], {f"{p}/{w}":round(v/n[k],1) for (p,w),v in sorted(agg[k].items())})
