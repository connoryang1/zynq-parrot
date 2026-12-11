"""Check each boot transcript, then summarize comparisons within boots."""
import csv
import gzip
import json
from pathlib import Path
import re
from statistics import median
import sys

def numbers(line):
    return {key: int(value) for key, value in re.findall(r'(\w+)=(\d+)', line)}

def read_boot(path):
    if path.suffix == '.gz':
        with gzip.open(path, 'rt') as f:
            text = f.read()
    else:
        text = path.read_text()
    if re.search(r'CORE(?:\[0\])? FAIL|BSG FAIL|Test suite failed', text):
        raise ValueError(f'failed boot in {path}')
    text = text.split('BSG PASS', 1)[0] if 'BSG PASS' in text else ''
    assert re.search(r'CORE(?:\[0\])? PASS', text) and 'Test suite passed' in text
    order = numbers(next(line for line in text.splitlines() if line.startswith('PRPC_APP_ORDER ')))
    assert order['cases'] == 4
    blocks = re.split(r'^PRPC_APP_COMPLETE test=PRPCLOG1([0-3])C ', text, flags=re.M)
    assert len(blocks) == 9
    trial = order['trial']
    rows = []
    for position, (name, block) in enumerate(zip(blocks[1::2], blocks[2::2])):
        mode = int(name)
        assert mode == (3 * trial + position) % 4
        result = numbers(block.splitlines()[0])
        phase = numbers(next(l for l in block.splitlines() if l.startswith('PRPC_APP_PHASE ')))
        assert result['result'] == 0 and result['cycles'] > phase['body'] >= phase['run']
        assert phase['fixture'] == 2 and phase['mode'] == mode and phase['requests'] == phase['verified'] == 8
        per_report = 516 if mode % 2 else 513
        calls = 8 * per_report + 2
        assert phase['calls'] == calls
        assert phase['hardware_calls'] == (calls if mode >= 2 else 0)
        assert phase['software_calls'] == (calls if mode < 2 else 0)
        samples = [numbers(l) for l in block.splitlines() if l.startswith('PRPC_APP_REQUEST ')]
        assert [s['index'] for s in samples] == list(range(8))
        assert all(s['calls'] == per_report and s['arena'] == 40048 for s in samples)
        matches = re.findall(r'^PRPC_APP_REQUEST_REPORT index=(\d+) (\{[^\n]*\})', block, re.M)
        assert [int(index) for index, _ in matches] == list(range(8))
        assert all(json.loads(report) == EXPECTED for _, report in matches)
        rows.append((trial,position,'ipc' if mode < 2 else 'protected',
                     256 if mode % 2 else 1024,phase['calls'],phase['run'],result['cycles']))
    return rows

EXPECTED = dict(records=9479,malformed=0,raw_bytes=1048512,response_bytes=233293672,unknown_bytes=100,
                status_1xx=0,status_2xx=8542,status_3xx=890,status_4xx=47,status_5xx=0)
if not __debug__:
    raise RuntimeError('enable Python assertions for record validation')
rows = [row for f in sys.argv[1:] for row in read_boot(Path(f))]
assert sorted(set(r[0] for r in rows)) == [0,1,2,3] and len(rows) == 16
out = csv.writer(sys.stdout,lineterminator='\n')
out.writerow(('trial','position','transport','input_limit','calls','processing_cycles','lifetime_cycles'))
out.writerows(rows)
for metric, label in ((5,'processing'),(6,'lifetime')):
    for old, new in ((('ipc',1024),('ipc',256)),(('protected',1024),('protected',256)),
                     (('ipc',1024),('protected',1024)),(('ipc',256),('protected',256))):
        changes = []
        for trial in range(4):
            costs = {(r[2],r[3]):r[metric] for r in rows if r[0]==trial}
            changes.append(100*(1-costs[new]/costs[old]))
        old_total = sum(r[metric] for r in rows if (r[2], r[3]) == old)
        new_total = sum(r[metric] for r in rows if (r[2], r[3]) == new)
        print(label, old, new, 'median %.2f%%, range %.2f%% to %.2f%%, pooled %.2f%%' %
              (median(changes), min(changes), max(changes), 100*(1-new_total/old_total)),
              file=sys.stderr)
