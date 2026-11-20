#!/usr/bin/env python3
"""Summarize full reused-worker lifetimes and actual complete request timings."""
import argparse
import csv
import json
from pathlib import Path
import statistics
from check_log_report import check

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--sessions',type=Path,required=True)
parser.add_argument('--output',type=Path,required=True)
args=parser.parse_args();out=args.output;out.mkdir(parents=True,exist_ok=True)
sequences=[]
for trial in range(4):
    folder=args.sessions/f'board-trial{trial}'
    state=json.loads((folder/'session.json').read_text())
    assert state['state']=='passed' and state.get('released')
    sequences.extend(check(folder/'application-raw.log',trial,True,True))
assert len(sequences)==96
(out/'sequences.json').write_text(json.dumps(sequences,indent=2)+'\n')
flat=[];requests=[]
for row in sequences:
    p=row['phase'];n=p['requests'];times=[r['cycles'] for r in row['requests']]
    flat.append(dict(trial=row['trial'],case=row['case'],path=row['path'],
        total_cycles=row['total_cycles'],amortized_cycles=row['total_cycles']/n,
        caller_and_input_cycles=row['total_cycles']-p['body'],first_request_cycles=times[0],
        recurring_median_cycles=statistics.median(times[1:]) if n>1 else None,**p))
    for r in row['requests']:
        entry=dict(trial=row['trial'],case=row['case'],path=row['path'],sequence_requests=n,**r)
        entry['report']=json.dumps(r['report'],separators=(',',':'));requests.append(entry)

def csv_file(name,rows):
    with (out/name).open('w') as stream:
        writer=csv.DictWriter(stream,fieldnames=list(rows[0]),lineterminator='\n');writer.writeheader();writer.writerows(rows)
csv_file('sequences.csv',flat);csv_file('requests.csv',requests)
paths=['direct','ipc-narrow','hardware','ipc-wide']
cases=list(dict.fromkeys(r['case'] for r in flat));summary=[]
for case in cases:
    for n in [1,8]:
        for path in paths:
            rows=[r for r in flat if (r['case'],r['requests'],r['path'])==(case,n,path)]
            assert len(rows)==4
            entry={'case':case,'requests':n,'path':path,'trials':4}
            metrics=['total_cycles','amortized_cycles','caller_and_input_cycles','setup','init','run','fini','cleanup','body','first_request_cycles']
            if n>1:metrics+=['recurring_median_cycles']
            for metric in metrics:
                values=[r[metric] for r in rows]
                for label,fn in [('median',statistics.median),('mean',statistics.mean),('min',min),('max',max)]:
                    entry[metric+'_'+label]=fn(values)
            summary.append(entry)

def paired_saving(case,n,baseline):
    reductions=[];recurring=[]
    for trial in range(4):
        def select(path):return next(r for r in flat if (r['case'],r['requests'],r['path'],r['trial'])==(case,n,path,trial))
        hw,ipc=select('hardware'),select(baseline)
        reductions.append(100*(1-hw['amortized_cycles']/ipc['amortized_cycles']))
        if n>1:recurring.append(100*(1-hw['recurring_median_cycles']/ipc['recurring_median_cycles']))
    def stats(values):return dict(median=statistics.median(values),min=min(values),max=max(values),trials=values)
    result={'case':case,'requests':n,'baseline':baseline,'amortized_hardware_saving_percent':stats(reductions)}
    if recurring:result['recurring_hardware_saving_percent']=stats(recurring)
    return result

comparisons=[];best=[]
for case in cases:
    for n in [1,8]:
        baseline=min(['ipc-narrow','ipc-wide'],key=lambda path:next(s['amortized_cycles_median'] for s in summary if (s['case'],s['requests'],s['path'])==(case,n,path)))
        best.append(paired_saving(case,n,baseline))
        comparisons.extend(paired_saving(case,n,path) for path in ['ipc-narrow','ipc-wide'])
counts={'sequences':len(sequences),'requests':len(requests),'hardware_calls':sum(r['hardware_calls'] for r in flat),
    'software_calls':sum(r['software_calls'] for r in flat),'trials':4}
assert counts['requests']==432
reuse=[]
for case in cases:
    for path in paths:
        values=[]
        for trial in range(4):
            def select(n):return next(r['amortized_cycles'] for r in flat if (r['case'],r['path'],r['trial'],r['requests'])==(case,path,trial,n))
            values.append(100*(1-select(8)/select(1)))
        reuse.append(dict(case=case,path=path,amortized_reuse_saving_percent=dict(
            median=statistics.median(values),min=min(values),max=max(values),trials=values)))
(out/'summary.json').write_text(json.dumps(dict(counts=counts,summaries=summary,comparisons=comparisons,
    best_tested_ipc=best,reuse_comparisons=reuse),indent=2)+'\n')
# Entries for N=1 have no recurring interval; use a common CSV column set.
keys=list(dict.fromkeys(k for row in summary for k in row))
with (out/'summary.csv').open('w') as stream:
    writer=csv.DictWriter(stream,fieldnames=keys,lineterminator='\n');writer.writeheader();writer.writerows(summary)
print(json.dumps({'counts':counts,'best_tested_ipc':best},indent=2))

import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
plt.rcParams.update({'font.size':9,'pdf.fonttype':42,'svg.fonttype':'none'})
for name in ['amortized-cost','request-cost']:
    fig,axes=plt.subplots(1,3,figsize=(11,3.6),constrained_layout=True)
    for ax,case in zip(axes,cases):
        for group,color in enumerate(['#8b8b8b','#16836b']):
            ys=[];low=[];high=[]
            for path in paths:
                n=[1,8][group] if name=='amortized-cost' else 8
                field='amortized_cycles' if name=='amortized-cost' else ['first_request_cycles','recurring_median_cycles'][group]
                s=next(s for s in summary if (s['case'],s['requests'],s['path'])==(case,n,path))
                y=s[field+'_median']/1e6;ys.append(y);low.append(y-s[field+'_min']/1e6);high.append(s[field+'_max']/1e6-y)
            label=['One request / lifetime','Eight requests / lifetime'][group] if name=='amortized-cost' else ['First complete request','Median of requests 2–8'][group]
            ax.bar([i+(group-.5)*.36 for i in range(4)],ys,.36,color=color,label=label,
                yerr=[low,high],capsize=2,error_kw={'elinewidth':.8})
        ax.set_xticks(range(4));ax.set_xticklabels(paths,rotation=25)
        ax.set_title(case.replace('nasa-jul95-prefix-','')+' byte prefix ceiling')
        ax.set_ylabel('Million cycles per complete request')
        ax.grid(axis='y',alpha=.2);ax.set_axisbelow(True)
    handles,labels=axes[0].get_legend_handles_labels();fig.legend(handles,labels,loc='outside upper center',ncol=2)
    fig.supxlabel('Includes startup and cleanup, divided by completed requests' if name=='amortized-cost' else
        'Validated request intervals; lifecycle remains included in the separate amortized-cost figure')
    for extension in ['pdf','svg','png']:fig.savefig(out/(name+'.'+extension),dpi=180)
    plt.close(fig)
for path in out.glob('*.svg'):path.write_text('\n'.join(line.rstrip() for line in path.read_text().splitlines())+'\n')
