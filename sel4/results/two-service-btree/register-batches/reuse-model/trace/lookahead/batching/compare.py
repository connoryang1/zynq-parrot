"""Validate each replay against the request stream, then total cycles by placement."""
import argparse
import csv
import gzip
from itertools import groupby
from pathlib import Path
import re
from statistics import median
import sys

PHASE = re.compile(r'^SHARD_BATCH pass=(\d+) window=(\d+) mode=(\d+) calls=(\d+) '
                   r'protected=(\d+) bindings=(\d+) cycles=(\d+)$', re.M)


def expected_counts(window, width, selective):
    batches = [((len(list(group)) + width - 1) // width)
               for _, group in groupby(request // 64 for request in window)]
    bound = [n for n in batches if selective and n >= 8]
    return sum(batches), sum(bound), len(bound)


def read_boot(path, counts):
    if path.suffix == '.gz':
        with gzip.open(path, 'rt') as stream:
            text = stream.read()
    else:
        text = path.read_text()
    log, _, status = text.partition('RUNNER_EXIT=')
    if (not status.startswith('0\n') or 'Test suite passed.' not in log or
            'CORE PASS' not in log or 'BSG PASS' not in log or
            re.search(r'Test suite failed|CORE(?:\[0\])? FAIL|BSG FAIL', text)):
        raise ValueError(f'{path}: incomplete or failed test')
    rows = PHASE.findall(log)
    order = [(p, w, (w + step) % 4) for p in range(2)
             for w in (range(96) if p == 0 else reversed(range(96)))
             for step in (range(4) if p == 0 else reversed(range(4)))]
    if len(rows) != len(order):
        raise ValueError(f'{path}: expected {len(order)} timed phases')
    sums = {}
    for fields, phase in zip(rows, order):
        p, w, mode, calls, hw, binds, cycles = map(int, fields)
        if ((p, w, mode) != phase or (calls, hw, binds) != counts[w,mode] or cycles <= 0):
            raise ValueError(f'{path}: invalid phase at {phase}')
        key = (p, w // 32, mode)
        sums[key] = sums.get(key, 0) + cycles
    return sums


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('logs', type=Path, nargs=3, help='ordered FPGA transcripts')
source = Path(__file__).with_name('trace_requests.h').read_text().split('=', 1)[1]
windows = [list(map(int, re.findall(r'\d+', s))) for s in re.findall(r'\{([^{}]+)\}', source)]
if len(windows) != 96 or any(len(w) != 256 or max(w) >= 128 for w in windows):
    raise ValueError('malformed trace header')
counts = {(i,m): expected_counts(w, 1 if m < 2 else 4, m % 2)
          for i,w in enumerate(windows) for m in range(4)}
records = [read_boot(path, counts) for path in parser.parse_args().logs]
out = csv.writer(sys.stdout, lineterminator='\n')
out.writerow(('boot','pass','placement','ipc_scalar','scan_scalar','ipc_batch','scan_batch'))
for i, totals in enumerate(records, 1):
    for p in range(2):
        for seed in range(3):
            out.writerow((i, p, seed, *(totals[p,seed,m] for m in range(4))))
for seed in range(3):
    for label, a, b in [('scalar scan vs IPC',1,0), ('batch scan vs IPC',3,2),
                        ('batched IPC vs scalar IPC',2,0)]:
        saved = [100*(1-t[p,seed,a]/t[p,seed,b]) for t in records for p in range(2)]
        print(f'placement {seed}, {label}: {median(saved):.2f}% fewer cycles '
              f'(range {min(saved):.2f}% to {max(saved):.2f}%)', file=sys.stderr)
    for m in (1,3):
        traffic = [counts[i,m] for i in range(32*seed, 32*seed+32)]
        print(f'placement {seed}, mode {m}: calls/protected/bindings',
              *(sum(col) for col in zip(*traffic)), file=sys.stderr)
