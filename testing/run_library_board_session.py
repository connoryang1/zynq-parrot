#!/usr/bin/env python3
"""Reserve the shared board for a complete, serialized library measurement session."""
import argparse
from datetime import datetime, timezone
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

from check_library_target import check

root = Path(__file__).resolve().parents[1]
scripts = root/'codex-skills/bp-fpga-synthesis/scripts'
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--images', type=Path, required=True)
parser.add_argument('--package', type=Path, required=True)
parser.add_argument('--bit-sha', required=True)
parser.add_argument('--output', type=Path, required=True)
parser.add_argument('--host', default='xilinx@192.168.4.35')
parser.add_argument('--trials', type=int, default=3)
parser.add_argument('--timeout-ms', type=int, default=120000)
args = parser.parse_args()
assert re.fullmatch('[0-9a-f]{64}', args.bit_sha) and args.trials > 0 and args.timeout_ms > 0
manifest = json.loads((args.images/'manifest.json').read_text())
assert manifest.get('boot_mode', '').startswith('machine'), 'FPGA startup requires a machine-mode NBF'
for item in manifest['images']:
    assert hashlib.sha256(Path(item['nbf']).read_bytes()).hexdigest() == item['sha256']
assert len(manifest['images']) == 5
args.output.mkdir(parents=True, exist_ok=True)
env = os.environ.copy()
env.update(PYNQ_BITSTREAM_SHA256=args.bit_sha, PYNQ_CONTROL_PROGRAM_TIMEOUT_MS=str(args.timeout_ms),
           PYNQ_CONTROL_PROGRAM_FOREGROUND='1')
state = {'started': datetime.now(timezone.utc).isoformat(), 'pid': os.getpid(),
         'lock': '/home/coyang/fpga-artifacts/pynq-session.lock',
         'package': str(args.package), 'bit_sha256': args.bit_sha, 'images': manifest,
         'all_three_reservation_acknowledgments': True,
         'commands': [], 'runs': [], 'state': 'preflight'}

def save():
    (args.output/'session.json').write_text(json.dumps(state, indent=2)+'\n')

def command(argv, name, require=True):
    path = args.output/(name+'.log')
    with path.open('w') as stream:
        result = subprocess.run(list(map(str, argv)), env=env, stdout=stream,
                                stderr=subprocess.STDOUT, text=True)
    result.stdout = path.read_text(errors='replace')
    state['commands'].append({'command': list(map(str, argv)), 'log': name+'.log', 'rc': result.returncode})
    save()
    print(name, 'rc='+str(result.returncode), flush=True)
    if require: result.check_returncode()
    return result

def recovery():
    if not env.get('PYNQ_POWER_STATE_URL'):
        fallback = Path('/home/coyang/power_cycle.sh').read_text()
        urls = set(re.findall(r'https?://[^\s\x27\x22]+', fallback))
        assert len(urls) == 1, 'cannot resolve local power controller'
        env['PYNQ_POWER_STATE_URL'] = urls.pop()
    command([scripts/'power_cycle_pynq.sh', args.host], 'recovery-power')
    command([scripts/'wait_pynq_ready.sh', args.host], 'recovery-ready')
    command([scripts/'load_pynq_overlay.sh', args.host], 'recovery-overlay')

# Open the pre-existing inode only. Do not create, truncate, replace, or unlink it.
with open(state['lock'], 'rb') as reservation:
    try:
        fcntl.flock(reservation, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        print('BOARD_BUSY: continuing offline; no board interaction occurred', flush=True)
        raise SystemExit(75)
    state['state'] = 'reserved'; save()
    print('SESSION_RESERVED', flush=True)
    changed, run_started = False, False
    try:
        preflight = command(['ssh','-o','BatchMode=yes',args.host,
            'cd ~/zynq-parrot/cosim/black-parrot-example/zynq && '
            'sha256sum control-program && test -f build.log && '
            '! grep -q -- -DDRAM_TEST build.log'], 'preflight')
        runner = re.search(r'^([0-9a-f]{64})\s+control-program$', preflight.stdout, re.M)
        assert runner, 'unidentified runner'
        env['PYNQ_CONTROL_PROGRAM_SHA256'] = runner[1]
        state['runner_sha256'] = runner[1]
        staged = command([scripts/'stage_pynq_artifacts.sh', args.package, args.host]+
                         [item['nbf'] for item in manifest['images']], 'stage', False)
        if staged.returncode == 75: raise RuntimeError('another board-side runner owns the board')
        changed = staged.returncode == 0
        staged.check_returncode()
        command([scripts/'load_pynq_overlay.sh', args.host], 'overlay')
        images = {item['name'][len('prpc-eval-'):]: item for item in manifest['images']}
        libraries = ['json', 'lz4', 'blake2', 'zlib']
        schedule = [(0, 'control')] + [(trial, lib) for trial in range(args.trials)
                    for lib in libraries[trial % 4:] + libraries[:trial % 4]]
        for trial, library in schedule:
            name = f'{library}-trial{trial}'
            item = images[library]
            result = command([scripts/'run_pynq_serial.sh', args.host, item['nbf']], name, False)
            start = re.search(r'RUNNER_STARTED_PID=\d+ LOG=(/home/xilinx/bp-logs/[\w.-]+\.log)', result.stdout)
            run_started = bool(start)
            if start:
                command(['scp','-o','BatchMode=yes', args.host+':'+start[1],
                         args.output/(name+'-raw.log')], name+'-fetch')
            result.check_returncode()
            assert start and 'RUNNER_EXIT=0' in result.stdout
            assert re.search(r'CORE(?:\[0\])?\s+PASS', result.stdout), 'missing core PASS'
            if library != 'control':
                report = check(args.output/(name+'-raw.log'), library, manifest['samples'], True)
                (args.output/(name+'.json')).write_text(json.dumps(report, indent=2)+'\n')
            else:
                assert '[BSG-PASS]' in result.stdout
            state['runs'].append({'library': library, 'trial': trial, 'raw_log': name+'-raw.log'})
            save(); run_started = False
        state['state'] = 'passed'
    except BaseException as error:
        state['state'] = 'failed'; state['error'] = str(error)
        # A failed target run contaminates PL state. Recover before releasing
        # this session; a pre-launch ownership conflict must never reset a peer.
        if changed and run_started:
            try:
                recovery(); state['recovered'] = True
            except BaseException as recovery_error:
                state['recovery_error'] = str(recovery_error)
        raise
    finally:
        state['released'] = datetime.now(timezone.utc).isoformat(); save()
        print('SESSION_RELEASED', state['state'], flush=True)
