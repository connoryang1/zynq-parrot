#!/usr/bin/env python3
"""Generate reproducible tables and standalone figures from accepted operation rows."""
import argparse
import csv
import json
from pathlib import Path
import statistics

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--session', type=Path)
parser.add_argument('--output', type=Path)
parser.add_argument('--native', type=Path)
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
out = args.output or root/'software/results'
out.mkdir(parents=True, exist_ok=True)
native = json.loads((args.native or root/'software/results/library-native-summary.json').read_text())
hardware = []
hardware_modes = ('function','runtime-direct','staged','mailbox')
if args.session:
    state = json.loads((args.session/'session.json').read_text())
    assert state['state'] == 'passed' and 'released' in state
    source = []
    for run in state['runs']:
        if run['library'] != 'control':
            source.extend(json.loads((args.session/(run['library']+'-trial'+str(run['trial'])+'.json')).read_text())['rows'])
    if any(row['path']=='mailbox-packed' for row in source):
        hardware_modes += ('staged-packed','mailbox-packed')
    assert len(source) == 21*len(hardware_modes)*3
    for case in native:
        for mode in hardware_modes:
            rows = [row for row in source if row['case'] == case['case'] and row['path'] == mode]
            assert len(rows) == 3
            entry = {'case':case['case'], 'path':mode, 'trials':len(rows),
                     'samples_per_trial':rows[0]['samples'], 'calls':rows[0]['calls'],
                     'input_bytes':case['input_bytes'], 'output_bytes':case['output_bytes']}
            for metric in ('init','first','median','p95'):
                values = [row[metric] for row in rows]
                entry[metric+'_cycles'] = statistics.median(values)
                entry[metric+'_cycles_min'] = min(values)
                entry[metric+'_cycles_max'] = max(values)
            hardware.append(entry)
    (out/'library-fpga-summary.json').write_text(json.dumps(hardware,indent=2)+'\n')
    with (out/'library-fpga-summary.csv').open('w') as stream:
        writer = csv.DictWriter(stream,fieldnames=list(hardware[0]));writer.writeheader();writer.writerows(hardware)
    for case in native:
        rows = {row['path']:row for row in hardware if row['case']==case['case']}
        staged,mailbox,direct = (rows[p]['median_cycles'] for p in ('staged','mailbox','runtime-direct'))
        print(case['case'], 'function/direct/staged/mailbox=',
              '/'.join(str(rows[p]['median_cycles']) for p in ('function','runtime-direct','staged','mailbox')),
              'mailbox_reduction=%.2f%%'%(100*(staged-mailbox)/staged),
              'mailbox_vs_direct=%.3fx'%(mailbox/direct))
        if 'mailbox-packed' in rows:
            packed = rows['mailbox-packed']['median_cycles']
            print('  aligned_mailbox_vs_packed_reduction=%.2f%%'%(100*(packed-mailbox)/packed))

import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
plt.rcParams.update({'font.size':9,'pdf.fonttype':42,'svg.fonttype':'none'})
colors = {'function':'#777777','runtime-direct':'#277da8','staged':'#e69f00','mailbox':'#159774','process':'#a23e79',
          'staged-packed':'#b57120','mailbox-packed':'#75a397'}

def figure(kind):
    fig, axes = plt.subplots(2,2,figsize=(11,7),constrained_layout=True)
    modes = ('function','runtime-direct','process') if kind=='native' else hardware_modes
    for ax,library in zip(axes.flat,('json','lz4','blake2','zlib')):
        cases = [case for case in native if case['case'].startswith(library+'/')]
        width = .8/len(modes)
        for index,mode in enumerate(modes):
            ys,lo,hi = [],[],[]
            for case in cases:
                if kind=='native':
                    row=case['paths'][mode]; factor=1e-3; field='batch_ns_per_operation'
                    y=row[field+'_median']*factor; low=row[field+'_min']*factor; high=row[field+'_max']*factor
                else:
                    row=next(row for row in hardware if row['case']==case['case'] and row['path']==mode)
                    y=row['median_cycles'];low=row['median_cycles_min'];high=row['median_cycles_max']
                ys.append(y);lo.append(y-low);hi.append(high-y)
            ax.bar([i+(index-(len(modes)-1)/2)*width for i in range(len(cases))],ys,width,
                   label=mode,color=colors[mode],yerr=[lo,hi],capsize=2,error_kw={'elinewidth':.7})
        ax.set_title(library.upper() + (' — one-shot / 4-call stream' if library=='blake2' else
                                     ' — complete 3-call stream' if library=='zlib' else ''))
        ax.set_xticks(range(len(cases)));ax.set_xticklabels([case['case'].split('/')[1] for case in cases],rotation=30,ha='right')
        ax.set_yscale('log');ax.set_ylabel('µs per complete operation' if kind=='native' else 'cycles per complete operation')
        ax.grid(axis='y',which='major',alpha=.2);ax.set_axisbelow(True)
    handles,labels=axes[0,0].get_legend_handles_labels()
    fig.legend(handles,labels,loc='upper center',bbox_to_anchor=(.5,1.025),ncol=len(modes))
    fig.suptitle('Native: median of three batch averages (range across trials)' if kind=='native' else
                 'PYNQ-Z2: median of three 64-sample medians (range across trials)',y=1.065,fontsize=12)
    for extension in ('pdf','svg','png'):
        path = out/('library-'+kind+'.'+extension)
        fig.savefig(path,dpi=170,bbox_inches='tight')
        if extension == 'svg':
            path.write_text('\n'.join(line.rstrip() for line in path.read_text().splitlines())+'\n')
    plt.close(fig)

figure('native')
if hardware: figure('fpga')
