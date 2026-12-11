"""Select a visit-by-visit binding plan on boot one, then score it on two other boots."""
import argparse
import csv
import gzip
from pathlib import Path
import re
import sys

VISITS = ((2, 16, 4, 12, 16, 2, 12, 4), (1, 1, 1, 31, 31, 1, 1, 1))
SCAN, STORED = 256, 257
POLICIES = STORED + 1
PHASE = re.compile(r'^SHARD_QUEUE pass=(\d+) shape=(\d+) mode=(\d+) calls=(\d+) '
                   r'protected=(\d+) bindings=(\d+) cycles=(\d+)$', re.M)


def threshold_mask(visits):
    return sum(1 << visit for visit, length in enumerate(visits) if length >= 8)


def read_boot(path):
    if path.suffix == '.gz':
        with gzip.open(path, 'rt') as stream:
            text = stream.read()
    else:
        text = path.read_text()
    log, _, verdict = text.partition('RUNNER_EXIT=')
    if (not verdict.startswith('0\n') or 'Test suite passed.' not in log or
            'CORE PASS' not in log or 'BSG PASS' not in log or
            re.search(r'Test suite failed|CORE(?:\[0\])? FAIL|BSG FAIL', log)):
        raise ValueError(f'{path}: incomplete or failed run')
    rows = PHASE.findall(log)
    expected = [(p, shape, (71 * order + 19) % POLICIES) for p in range(2)
                for shape in ((0, 1) if p == 0 else (1, 0))
                for order in (range(POLICIES) if p == 0 else reversed(range(POLICIES)))]
    if len(rows) != len(expected):
        raise ValueError(f'{path}: expected {len(expected)} phases, found {len(rows)}')
    totals = {}
    for row, phase in zip(rows, expected):
        p, shape, mode, calls, protected, bindings, cycles = map(int, row)
        if (p, shape, mode) != phase:
            raise ValueError(f'{path}: unexpected phase order')
        visits = VISITS[shape]
        mask = mode if mode < SCAN else threshold_mask(visits)
        enabled = [n for i, n in enumerate(visits) if mask & (1 << i)]
        if (calls, protected, bindings) != (sum(visits), sum(enabled), len(enabled)) or cycles <= 0:
            raise ValueError(f'{path}: route or timer mismatch at {phase}')
        key = (shape, mode)
        totals[key] = totals.get(key, 0) + cycles
    return totals


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('logs', nargs=3, type=Path, help='FPGA logs in boot order')
records = [read_boot(path) for path in parser.parse_args().logs]
writer = csv.writer(sys.stdout, lineterminator='\n')
writer.writerow(('boot', 'shape', 'selected_on_boot1', 'threshold_mask', 'ipc', 'scan',
                 'stored_length', 'threshold_plan', 'selected_plan', 'fastest_this_boot',
                 'fastest_plan_cycles'))
for shape, visits in enumerate(VISITS):
    threshold = threshold_mask(visits)
    selected = min(range(256), key=lambda mode: records[0][shape, mode])
    for boot, costs in enumerate(records, 1):
        fastest = min(range(256), key=lambda mode: costs[shape, mode])
        writer.writerow((boot, shape, selected, threshold, costs[shape, 0], costs[shape, SCAN],
                         costs[shape, STORED], costs[shape, threshold], costs[shape, selected],
                         fastest, costs[shape, fastest]))
