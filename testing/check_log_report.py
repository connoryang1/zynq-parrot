#!/usr/bin/env python3
"""Check complete application lifetimes, phases, routes and independent reports."""
import argparse
import json
import math
from pathlib import Path
import re

def fields(line):
    return {key:int(value) for key,value in re.findall(r'(\w+)=(\d+)',line)}

def check(path,trial,physical=True,persistent=False):
    text=path.read_text(errors='replace').replace('\r','')
    assert 'All is well in the universe' in text,'missing complete guest suite verdict'
    assert not re.search(r'BSG FAIL|\[BSG-FAIL\]|CORE(?:\[\d+\])?\s+FAIL|\*\*\* FAILURES DETECTED|target runtime limit|Test PRPCLOG\w+ failed',text)
    if physical:
        assert re.search(r'CORE(?:\[0\])?\s+PASS',text) and 'BSG PASS' in text
    orders=re.findall(r'PRPC_APP_ORDER trial=(\d+) cases=(\d+)',text)
    modes=[0,1,2,3] if physical else [0,1,3]
    assert orders==[(str(trial),str((6 if persistent else 3)*len(modes)))],'wrong order/case metadata'
    root=Path(__file__).resolve().parents[1]
    fixtures=json.loads((root/'software/applications/log_report/fixtures.json').read_text())['cases']
    rows=[];current=None
    for line in text.splitlines():
        match=re.search(r'PRPC_APP_COMPLETE test=(\w+) cycles=(\d+) result=(\d+)',line)
        if match:
            if current:assert 'phase' in current and 'report' in current
            assert match[3]=='0','application failed'
            current={'test':match[1],'total_cycles':int(match[2]),'requests':[]};rows.append(current)
        elif 'PRPC_APP_PHASE ' in line:
            assert current and 'phase' not in current
            current['phase']=fields(line)
        elif 'PRPC_APP_REPORT ' in line:
            assert current and 'report' not in current
            current['report']=json.loads(line.split('PRPC_APP_REPORT ',1)[1])
        elif 'PRPC_APP_REQUEST ' in line:
            assert current
            request=fields(line);assert request['index']==len(current['requests'])
            current['requests'].append(request)
        elif 'PRPC_APP_REQUEST_REPORT ' in line:
            assert current and current['requests']
            match=re.search(r'PRPC_APP_REQUEST_REPORT index=(\d+) (\{.*\})',line)
            assert match and int(match[1])==current['requests'][-1]['index']
            assert 'report' not in current['requests'][-1]
            current['requests'][-1]['report']=json.loads(match[2])
    assert len(rows)==len(modes)*(6 if persistent else 3) and current and 'report' in current
    seen=set()
    for row in rows:
        p=row['phase'];count=p.get('requests',1)
        key=p['fixture'],p['mode'],count;assert key not in seen;seen.add(key)
        assert p['fixture']<len(fixtures) and p['mode'] in modes
        fixture=fixtures[p['fixture']]
        assert count in ([1,8] if persistent else [1])
        assert row['test']==f'PRPCLOG{int(count==8)}{p["mode"]}{chr(65+p["fixture"])}'
        assert row['report']==json.loads(fixture['report']),'wrong application report'
        assert sum(p[k] for k in ('setup','init','run','fini','cleanup'))==p['body']
        assert row['total_cycles']>=p['body']>0 and p['run']>0
        output=32768 if p['mode']==3 else 2048
        per_request=math.ceil(fixture['original_bytes']/output)+1
        assert p['calls']==count*per_request+2
        if persistent:
            assert p['verified']==count and len(row['requests'])==count
            assert sum(r['cycles'] for r in row['requests'])<=p['run']
            for r in row['requests']:
                assert r['cycles']>0 and r['calls']==per_request
                assert r['report']==json.loads(fixture['report']),'wrong individual report'
                assert r['arena']>0 and r['arena']==row['requests'][0]['arena'],'private allocation grew across requests'
        if p['mode']==0:assert p['hardware_calls']==p['software_calls']==0
        elif p['mode']==2:assert p['hardware_calls']==p['calls'] and p['software_calls']==0
        else:assert p['software_calls']==p['calls'] and p['hardware_calls']==0
        row.update(case=fixture['name'],path={0:'direct',1:'ipc-narrow',2:'hardware',3:'ipc-wide'}[p['mode']],trial=trial)
    expected={(i,mode,count) for i in range(3) for mode in modes for count in ([1,8] if persistent else [1])};assert seen==expected
    rotated=modes[trial%len(modes):]+modes[:trial%len(modes)]
    if persistent:
        lengths=[1,8] if trial%2==0 else [8,1]
        assert [(r['phase']['mode'],r['phase']['requests'],r['phase']['fixture']) for r in rows]==[(m,n,i) for m in rotated for n in lengths for i in range(3)]
    else:assert [row['phase']['mode'] for row in rows]==[m for m in rotated for _ in range(3)]
    return rows

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log',type=Path);parser.add_argument('--trial',type=int,required=True)
    parser.add_argument('--qemu',action='store_true');parser.add_argument('--output',type=Path)
    parser.add_argument('--persistent',action='store_true')
    args=parser.parse_args();rows=check(args.log,args.trial,not args.qemu,args.persistent)
    if args.output:args.output.write_text(json.dumps(rows,indent=2)+'\n')
    print('VALID',len(rows),'complete sequences,',sum(r['phase'].get('requests',1) for r in rows),
          'requests with exact reports, route proofs and lifecycle totals')
