#!/usr/bin/env python3
"""Per miss-log window: cycles from the fg wakeup marker (0x7f2) to its user request (0x7f5) and the
timer ticks (tick_sched_timer entries) inside it. Usage: misslog_timeline.py <session-dir> [System.map]"""
import sys, collections; sys.path.insert(0,'tools')
import misslog_analyze as M
syms,keys=M.load_map(sys.argv[2] if len(sys.argv)>2 else '/home/coyang/kernel29-artifacts-restored/maps/k40-wakearm.System.map')
agg=collections.defaultdict(list)
for cfg,on,ent in M.parse(sys.argv[1]):
    if not ent: continue
    acc=0; last=None; marks={}; ticks=[]; prev=None; nI=collections.Counter(); ph='bgturn'
    for e in ent:
        t,c,a=e>>60,(e>>40)&0xfffff,e&((1<<40)-1)
        if last is not None: acc+=(c-last)&0xfffff
        last=c
        if t==3:
            ph=M.MARK_NEXT.get(a,ph); marks.setdefault(ph,acc); continue
        if ph in('tosw','sw','ret') : nI[t]+=1
        s=M.sym(syms,keys,a&~63) or ''
        if t==1 and s.startswith('tick_sched_timer'):
            if prev is None or acc-prev>20000: ticks.append(acc)
            prev=acc
    if 'tosw' not in marks or 'work' not in marks: continue
    a,b=marks['tosw'],marks['work']
    k=sum(1 for x in ticks if a<=x<b)
    agg[(cfg[0],cfg[2],on)].append(((b-a)/1000,k,nI[1],nI[2]))
for key,v in sorted(agg.items()):
    n=len(v); print(key,'n',n,'tosw->work k %.0f'%(sum(x[0] for x in v)/n),'ticks %.2f'%(sum(x[1] for x in v)/n),
      'I %.0f D %.0f'%(sum(x[2] for x in v)/n,sum(x[3] for x in v)/n), ' per-window:',' '.join('%.0f/%d'%(x[0],x[1]) for x in v))
