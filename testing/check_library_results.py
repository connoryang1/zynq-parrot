#!/usr/bin/env python3
"""Validate complete-operation library rows against the generated fixtures."""
import argparse
import json
from pathlib import Path
import re
import statistics


def fields(text):
    return dict(item.split('=', 1) for item in text.split() if '=' in item)


def check_native(path, fixtures, minimum):
    text = path.read_text()
    if 'PASS real libraries:' not in text or re.search(r'\bFAIL\b|Assertion .*failed', text):
        raise ValueError(f'{path}: missing successful workload verdict')
    controls = [fields(line) for line in text.splitlines() if line.startswith('PRPC_LIBRARY_TIMEBASE ')]
    if len(controls) != 1 or controls[0].get('counter') != 'CLOCK_MONOTONIC_RAW':
        raise ValueError(f'{path}: invalid timebase')
    rows = [fields(line) for line in text.splitlines() if line.startswith('PRPC_LIBRARY ')]
    expected = {(f['name'], mode) for f in fixtures for mode in ('function','runtime-direct','process')}
    seen = set()
    metadata = {f['name']: f for f in fixtures}
    for row in rows:
        key = row['case'], row['path']
        if key not in expected or key in seen:
            raise ValueError(f'{path}: unexpected/duplicate {key}')
        seen.add(key)
        fixture = metadata[key[0]]
        assert int(row['input']) == fixture['input_bytes']
        assert int(row['output']) == fixture['output_bytes']
        assert int(row['calls']) == (4 if fixture['operation'] == 'OP_HASH_STREAM' else
                                     3 if fixture['operation'] == 'OP_INFLATE_STREAM' else 1)
        assert int(row['samples']) >= minimum
        assert int(row['batch_operations']) >= int(row['samples'])
        assert int(row['batch_ns_per_operation']) == int(row['batch_ns']) // int(row['batch_operations'])
        if minimum >= 16: assert int(row['batch_ns']) >= 20000000
        assert all(int(row[k]) > 0 for k in ('init_ns','first_ns','batch_ns','batch_ns_per_operation'))
        ordered = [int(row[k]) for k in ('min_ns','median_ns','p95_ns','max_ns')]
        assert 0 < ordered[0] <= ordered[1] <= ordered[2] <= ordered[3]
        assert int(row['trial']) == int(controls[0]['trial'])
        if fixture['library'] == 'LIB_ZLIB': assert 32768 <= int(row['arena_bytes']) <= 65536
    if seen != expected: raise ValueError(f'{path}: missing {expected-seen}')
    return rows, int(controls[0]['timer_median_ns'])


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('logs', nargs='+', type=Path)
    parser.add_argument('--minimum-samples', type=int, default=128)
    parser.add_argument('--summary', type=Path)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    fixtures = json.loads((root/'software/results/library-fixtures.json').read_text())['cases']
    all_rows = []
    for path in args.logs:
        rows, timer = check_native(path, fixtures, args.minimum_samples)
        all_rows.extend(rows)
        print(f'VALID {path}: {len(rows)} exact operation/path rows; timer median={timer} ns, no subtraction')
    if args.summary:
        summary = []
        for fixture in fixtures:
            entry = {'case': fixture['name'], 'input_bytes': fixture['input_bytes'],
                     'output_bytes': fixture['output_bytes'], 'paths': {}}
            for mode in ('function','runtime-direct','process'):
                rows = [r for r in all_rows if (r['case'],r['path']) == (fixture['name'],mode)]
                values = [int(r['batch_ns_per_operation']) for r in rows]
                entry['paths'][mode] = {'trials':len(rows),'batch_ns_per_operation_median':statistics.median(values),
                    'batch_ns_per_operation_min':min(values),'batch_ns_per_operation_max':max(values)}
            summary.append(entry)
        args.summary.write_text(json.dumps(summary, indent=2)+'\n')

if __name__ == '__main__': main()
