"""Check normal-call FPGA records and report paired costs of batching across sessions."""
import argparse
import csv
import gzip
from pathlib import Path
import re
from statistics import median
import sys

PRICES = (125, 269, 309, 421, 503, 619, 709, 823)
REQUESTS = ((0,1),(1,2),(2,3),(3,4),(4,5),(5,6),(6,7),(7,8),
            (1,3),(2,5),(3,7),(4,9),(5,2),(6,4),(7,6),(0,8))
ORDER = (0, 1, 5, 2, 4, 3)


def expected_digest():
    mask = (1 << 64) - 1
    total = 0
    for session in range(32):
        index = session % len(REQUESTS)
        digest = 0
        for step in range(64):
            sku, quantity = REQUESTS[index]
            cents = PRICES[sku] * quantity
            for byte in ('{"cents":%d}' % cents).encode():
                digest = (31 * digest + byte) & mask
            index = (step + 1 + session + cents) % len(REQUESTS)
        total = (total + digest) & mask
    return total


def read_boot(path, rotation, expected):
    if path.suffix == '.gz':
        with gzip.open(path, 'rt') as stream:
            text = stream.read()
    else:
        text = path.read_text()
    log, _, status = text.partition('RUNNER_EXIT=')
    if (not status.startswith('0\n') or 'Test suite passed.' not in log or
            'CORE PASS' not in log or 'BSG PASS' not in log or
            re.search(r'CORE(?:\[0\])? FAIL|BSG FAIL|Test suite failed', text)):
        raise ValueError(f'{path}: incomplete or failed run')
    lines = [line for line in log.splitlines() if line.startswith('JSON_QUOTE ')]
    if len(lines) != 6:
        raise ValueError(f'{path}: incomplete application output')
    modes = {}
    for position, line in enumerate(lines):
        fields = dict(word.split('=') for word in line.split()[1:])
        row = {key: int(value) for key, value in fields.items()}
        condition = (ORDER[position] + rotation) % 6
        mode, width = condition // 2, (1,16)[condition % 2]
        calls = 2048 // width
        values = (row['pos'], row['mode'], row['batch'], row['requests'], row['calls'],
                  row['software'], row['hardware'], row['in'], row['out'], row['digest'])
        wanted = (position, mode, width, 2048, calls, calls+2 if mode == 1 else 0,
                  calls+2 if mode == 2 else 0, 32*384, 32*512, expected)
        if values != wanted:
            raise ValueError(f'{path}: wrong condition, route, output or call count')
        phases = [row[key] for key in ('setup','init','run','fini','cleanup')]
        if min(phases) < 0 or row['run'] <= 0 or row['body'] < sum(phases):
            raise ValueError(f'{path}: invalid timing')
        modes[mode,width] = row
    return modes


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('logs', nargs=6, type=Path, help='FPGA logs in rotation order')
records = [read_boot(path, trial, expected_digest()) for trial, path in enumerate(parser.parse_args().logs)]
out = csv.writer(sys.stdout, lineterminator='\n')
out.writerow(('rotation','path','width','calls','processing_cycles','lifetime_cycles'))
for trial, modes in enumerate(records):
    for (mode,width), row in sorted(modes.items()):
        out.writerow((trial, ('direct','ipc','protected')[mode],width,row['calls'],row['run'],row['body']))
for old,new,label in (((1,1),(2,1),'protected vs IPC, one per call'),
                      ((1,16),(2,16),'protected vs IPC, sixteen per call'),
                      ((1,1),(1,16),'batching on ordinary IPC'),
                      ((2,1),(2,16),'batching on protected RPC')):
    savings = [100*(1-m[new]['body']/m[old]['body']) for m in records]
    print(f'{label}: median lifetime saving {median(savings):.2f}% '
          f'(range {min(savings):.2f}% to {max(savings):.2f}%)', file=sys.stderr)

# Pair all differences within a boot to preserve the rotation control.
def batch_saving(boot, route):
    scalar, batched = boot[route, 1], boot[route, 16]
    return (scalar['run'] - batched['run']) / (scalar['calls'] - batched['calls'])


for mode, label in enumerate(('direct', 'ipc', 'protected')):
    gross = [batch_saving(boot, mode) for boot in records]
    above_direct = [saving - batch_saving(boot, 0) for saving, boot in zip(gross, records)]
    print(f'{label}: processing cycles saved per avoided call '
          f'{median(gross):.0f} ({min(gross):.0f}–{max(gross):.0f}), '
          f'above direct {median(above_direct):.0f} '
          f'({min(above_direct):.0f}–{max(above_direct):.0f})', file=sys.stderr)
