#!/usr/bin/env python3
"""Validate all four physical trials and summarize full application costs."""
import argparse
import csv
import json
from pathlib import Path
import statistics

from check_log_report import check

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--sessions',type=Path,required=True)
parser.add_argument('--output',type=Path,required=True)
args=parser.parse_args();args.output.mkdir(parents=True,exist_ok=True)
rows=[]
for trial in range(4):
    folder=args.sessions/f'board-trial{trial}'
    state=json.loads((folder/'session.json').read_text())
    assert state['state']=='passed' and state.get('released')
    rows.extend(check(folder/'application-raw.log',trial,True))
assert len(rows)==48
(args.output/'jobs.json').write_text(json.dumps(rows,indent=2)+'\n')
flat=[]
for row in rows:
    p=row['phase']
    flat.append(dict(trial=row['trial'],case=row['case'],path=row['path'],total_cycles=row['total_cycles'],
        caller_and_input_cycles=row['total_cycles']-p['body'],**p))
with (args.output/'jobs.csv').open('w') as stream:
    writer=csv.DictWriter(stream,fieldnames=list(flat[0]),lineterminator='\n');writer.writeheader();writer.writerows(flat)
summary=[];comparisons=[]
paths=['direct','ipc-narrow','hardware','ipc-wide']
cases=list(dict.fromkeys(row['case'] for row in rows))
for case in cases:
    for path in paths:
        selected=[r for r in flat if r['case']==case and r['path']==path]
        assert len(selected)==4
        entry={'case':case,'path':path,'trials':4}
        for metric in ['total_cycles','caller_and_input_cycles','setup','init','run','fini','cleanup','body']:
            values=[r[metric] for r in selected]
            for label,fn in [('median',statistics.median),('mean',statistics.mean),('min',min),('max',max)]:
                entry[metric+'_'+label]=fn(values)
        summary.append(entry)
    for baseline in ['ipc-narrow','ipc-wide']:
        hw=[next(r for r in flat if r['trial']==t and r['case']==case and r['path']=='hardware') for t in range(4)]
        ipc=[next(r for r in flat if r['trial']==t and r['case']==case and r['path']==baseline) for t in range(4)]
        entry={'case':case,'baseline':baseline}
        for metric in ['total_cycles','run']:
            reductions=[100*(1-h[metric]/i[metric]) for h,i in zip(hw,ipc)]
            entry[metric+'_hardware_reduction_percent']={'median':statistics.median(reductions),'min':min(reductions),'max':max(reductions),'trials':reductions}
        comparisons.append(entry)
counts={'complete_jobs':len(rows),'hardware_calls':sum(r['hardware_calls'] for r in flat),
    'software_calls':sum(r['software_calls'] for r in flat),'trials':4}
(args.output/'summary.json').write_text(json.dumps({'counts':counts,'summaries':summary,'comparisons':comparisons},indent=2)+'\n')
with (args.output/'summary.csv').open('w') as stream:
    writer=csv.DictWriter(stream,fieldnames=list(summary[0]),lineterminator='\n');writer.writeheader();writer.writerows(summary)
for item in comparisons:
    print(item['case'],item['baseline'],item['total_cycles_hardware_reduction_percent'])

import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
plt.rcParams.update({'font.size':9,'pdf.fonttype':42,'svg.fonttype':'none'})
colors=['#7a7a7a','#d99022','#16836b','#655baa']
fig,axes=plt.subplots(1,3,figsize=(11,3.5),constrained_layout=True)
for ax,case in zip(axes,cases):
    selected=[next(s for s in summary if s['case']==case and s['path']==p) for p in paths]
    y=[s['total_cycles_median']/1e6 for s in selected]
    low=[v-s['total_cycles_min']/1e6 for v,s in zip(y,selected)]
    high=[s['total_cycles_max']/1e6-v for v,s in zip(y,selected)]
    ax.bar(paths,y,color=colors,yerr=[low,high],capsize=3,error_kw={'elinewidth':1})
    ax.set_title(case.replace('nasa-jul95-prefix-','')+' byte prefix ceiling')
    ax.set_ylabel('Million cycles per complete application job')
    ax.tick_params(axis='x',rotation=25);ax.grid(axis='y',alpha=.2);ax.set_axisbelow(True)
fig.suptitle('Same FPGA and OS; fresh caller and worker; median and full range of four order rotations')
for extension in ['pdf','svg','png']:fig.savefig(args.output/('complete-job.'+extension),dpi=180)
plt.close(fig)
fig,axes=plt.subplots(1,3,figsize=(11,3.5),constrained_layout=True)
for ax,case in zip(axes,cases):
    selected=[next(s for s in summary if s['case']==case and s['path']==p) for p in paths]
    bottom=[0]*4
    for label,fields,color in [('Caller lifecycle and input',['caller_and_input_cycles'],'#b7b7b7'),
            ('Worker lifecycle',['setup','init','fini','cleanup'],'#5285a5'),('Application processing',['run'],'#d99022')]:
        values=[sum(s[f+'_mean'] for f in fields)/1e6 for s in selected]
        ax.bar(paths,values,bottom=bottom,label=label,color=color)
        bottom=[a+b for a,b in zip(bottom,values)]
    ax.set_title(case.replace('nasa-jul95-prefix-','')+' byte prefix ceiling')
    ax.set_ylabel('Mean million cycles per complete job');ax.tick_params(axis='x',rotation=25)
    ax.grid(axis='y',alpha=.2);ax.set_axisbelow(True)
handles,labels=axes[0].get_legend_handles_labels();fig.legend(handles,labels,loc='outside upper center',ncol=3)
for extension in ['pdf','svg','png']:fig.savefig(args.output/('job-phases.'+extension),dpi=180)
plt.close(fig)
# Stable text artifacts without generated trailing whitespace.
for path in args.output.glob('*.svg'):path.write_text('\n'.join(line.rstrip() for line in path.read_text().splitlines())+'\n')
