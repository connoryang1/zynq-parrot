"""Usage: misslog_objects.py <session> ["<fg_kib> <policy>"]. Attribute miss-log D lines (phases bgturn/wake) of each window to kernel objects printed by k47d (BPOBJ lines)."""
import sys, re, collections
sys.path.insert(0, 'tools'); import misslog_analyze as M
sess=sys.argv[1]; keep=True; objs={}; cur=None; pend=[]; out=collections.defaultdict(list)
def ranges(o):
    r=[]; ts,tsz=o['ts']
    r.append(('ts_head1k',ts,ts+1024)); r.append(('ts_rest',ts+1024,ts+tsz))
    for i,p in enumerate(o['stk']): r.append(('stack_top1k' if i==3 else 'stack',p,p+4096))
    for n in ('mm','sig','sh','cred','files'): r.append((n,o[n],o[n]+1024))
    return r
for l in open(f"{sess}/console.log", errors="ignore"):
    l=l.replace('\r','')
    m=re.search(r"BPOBJ pid=(\d+) ts=(\w+)/(\w+) stk=(\w+),(\w+),(\w+),(\w+) mm=(\w+) sig=(\w+) sh=(\w+) cred=(\w+) files=(\w+) rq=(\w+) fq=(\w+)/(\w+)", l)
    if m:
        g=[int(x,16) for x in m.groups()[1:]]
        objs[int(m.group(1))]=dict(ts=(g[0],g[1]),stk=g[2:6],mm=g[6],sig=g[7],sh=g[8],cred=g[9],files=g[10],rq=g[11],fq=(g[12],g[13])); continue
    m=re.search(r"REPLAYFP_CONFIG .*fg_kib=(\d+) .*policy=(\S+)", l)
    if m: pend=[]; keep=(len(sys.argv)<3 or (m.group(1)+' '+m.group(2))==sys.argv[2]); continue
    m=re.search(r"MISSLOG ([0-9a-f]{5}) ([0-9a-f]{16})", l)
    if m: pend.append(int(m.group(2),16)); continue
    m=re.search(r"REPLAYFP_RESULT .*enabled=(\d)", l)
    if m:
        if pend and keep: out[int(m.group(1))].append((M.split(pend), dict(objs)))
        pend=[]
for on, ws in sorted(out.items()):
    for ph in ('bgturn','wake','tosw','ret'):
        c=collections.Counter()
        for w,ob in ws:
            rs=[]
            for pid,o in ob.items(): rs += [(f"{n}", a, b) for n,a,b in ranges(o)]
            any_o=next(iter(ob.values())) if ob else None
            for t,a in w.get(ph,[]):
                if t!=2: continue
                hit=[n for n,x,y in rs if x<=a<y]
                if not hit and any_o:
                    rq=any_o['rq']; fq,fs=any_o['fq']
                    if rq<=a<rq+8192: hit=['rq']
                    elif fq<=a<fq+fs*64: hit=['futex_bucket']
                    elif 0x80200000<=a<0x81949000: hit=['kernel_image']
                c[hit[0] if hit else 'other']+=1
        n=len(ws); print(f"on={on} {ph:6} " + '  '.join(f"{k} {v/n:.1f}" for k,v in c.most_common()))
print('objects:', len(objs))
