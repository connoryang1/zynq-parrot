#!/usr/bin/env python3
"""Validate target complete-operation samples, including printed quantiles."""
import argparse
import json
from pathlib import Path
import re

FIELDS = 'fixture mode calls samples input output init first min median p95 max arena'.split()
MODES = ('function', 'runtime-direct', 'staged', 'mailbox', 'staged-packed', 'mailbox-packed')


def check(path, library, minimum=64, physical=False):
    text = path.read_text().replace('\r', '')
    # The host heartbeat can interrupt even an individual hexadecimal value.
    text = re.sub(r'ps\.cpp: Heartbeat - [^\n]*\n', '', text)
    assert '[BSG-PASS] protected real library operations' in text, 'guest did not pass'
    assert not re.search(r'\[BSG-FAIL\]|BSG FAIL|CORE(?:\[\d+\])? FAIL|runtime limit|TIMEOUT', text), 'failed run'
    if physical:
        assert re.search(r'CORE(?:\[0\])?\s+PASS', text), 'missing physical core verdict'
        assert 'BSG PASS' in text, 'missing physical host verdict'
    headers = re.findall(r'PRPC_LIBRARY_TARGET config=(0x[0-9a-f]+)\s+rows=(0x[0-9a-f]+)', text)
    assert len(headers) == 1, 'missing or repeated report'
    config, count = map(lambda value: int(value, 16), headers[0])
    samples, all_sizes, modes = config & 255, (config >> 8) & 1, (config >> 16) & 63
    assert minimum <= samples <= 128 and modes and not config & ~0x3f01ff
    root = Path(__file__).resolve().parents[1]
    fixtures = json.loads((root/'software/results/library-fixtures.json').read_text())['cases']
    expected = {(index, mode) for index, fixture in enumerate(fixtures)
                if fixture['name'].split('/')[0] == library and
                (all_sizes or (fixture['input_bytes'] <= 100 and fixture['output_bytes'] <= 64))
                for mode in range(6) if modes & (1 << mode)}
    matches = re.findall(r'PRPC_LIBRARY_CYCLES name=([^\s]+) fields=([^\n]*?) raw=([^\n]*)', text)
    assert len(matches) == count == len(expected), 'incomplete row count'
    rows, seen = [], set()
    for name, fields, raw in matches:
        values = fields.split()
        assert len(values) == len(FIELDS)
        row = dict(zip(FIELDS, (int(value, 16) for value in values)))
        key = row['fixture'], row['mode']
        assert key in expected and key not in seen, 'duplicate/unexpected fixture and mode'
        seen.add(key)
        fixture = fixtures[row['fixture']]
        assert name == fixture['name']
        assert row['input'] == fixture['input_bytes'] and row['output'] == fixture['output_bytes']
        assert row['calls'] == (4 if fixture['operation'] == 'OP_HASH_STREAM' else
                                3 if fixture['operation'] == 'OP_INFLATE_STREAM' else 1)
        values = [int(value, 16) for value in raw.split()]
        assert row['samples'] == len(values) == samples
        ordered = sorted(values)
        assert ordered[0] > 0 and row['init'] > 0 and row['first'] > 0
        assert [row[k] for k in ('min', 'median', 'p95', 'max')] == [
            ordered[0], ordered[samples//2], ordered[(samples*95+99)//100-1], ordered[-1]]
        if library == 'zlib': assert 32768 <= row['arena'] <= 65536
        row.update(case=name, path=MODES[row['mode']], raw=values)
        rows.append(row)
    assert seen == expected
    return {'log': str(path), 'library': library, 'config': config, 'rows': rows}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--library', choices=('json','lz4','blake2','zlib'), required=True)
    parser.add_argument('--minimum-samples', type=int, default=64)
    parser.add_argument('--physical', action='store_true')
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    report = check(args.log, args.library, args.minimum_samples, args.physical)
    if args.output: args.output.write_text(json.dumps(report, indent=2)+'\n')
    print(f'VALID {len(report["rows"])} {args.library} operation/path rows; raw quantiles recomputed')
