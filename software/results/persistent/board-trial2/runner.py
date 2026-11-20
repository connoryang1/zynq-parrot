#!/usr/bin/env python3
"""Run one counterbalanced application trial under the entire-board reservation."""
import argparse
from datetime import datetime, timezone
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

from check_log_report import check

root=Path(__file__).resolve().parents[1]
scripts=root/'codex-skills/bp-fpga-synthesis/scripts'
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--trial',type=int,choices=range(4),required=True)
parser.add_argument('--output',type=Path,required=True)
parser.add_argument('--images',type=Path,default=root/'logs/protected-library-application-20261120/images.json')
parser.add_argument('--host',default='xilinx@192.168.4.35')
parser.add_argument('--timeout-ms',type=int,default=600000)
parser.add_argument('--wait-for-board',action='store_true',help='queue on the existing session lock without board interaction')
args=parser.parse_args()
package=Path('/home/coyang/zynq-parrot/logs/fpga/20261101T234415Z-a0d6756c/black_parrot_bd_1.zynq.pynqz2.tar.xz.b64')
control=root/'logs/protected-library-evaluation-20261120/accepted-images-aligned/prpc-eval-control.nbf'
manifest=json.loads(args.images.read_text());item=manifest['images'][args.trial]
assert item['trial']==args.trial
assert hashlib.sha256(Path(item['nbf']).read_bytes()).hexdigest()==item['sha256']
assert hashlib.sha256(package.read_bytes()).hexdigest()=='d20125f18c7abe6065b792d21310414d4af9548ab3986d5a979df273ab18d389'
env=os.environ.copy();env.update(
    PYNQ_BITSTREAM_SHA256='b78b54c3e139a8cc44cb803a3424979bc507dcdfc11a67280261d2ac9b3b42bc',
    PYNQ_CONTROL_PROGRAM_SHA256='2dd9c411614af25025b0b3770fba133c35f3652ad0fa6bf51786a3754a217c30',
    PYNQ_CONTROL_PROGRAM_FOREGROUND='1',PYNQ_CONTROL_PROGRAM_TIMEOUT_MS=str(args.timeout_ms))
assert args.timeout_ms>0
args.output.mkdir(parents=True,exist_ok=True)
shutil.copyfile(__file__,args.output/'runner.py')
state={'started':datetime.now(timezone.utc).isoformat(),'pid':os.getpid(),'trial':args.trial,
    'lock':'/home/coyang/fpga-artifacts/pynq-session.lock','image':item,
    'package':str(package),'bit_sha256':env['PYNQ_BITSTREAM_SHA256'],
    'runner_sha256':env['PYNQ_CONTROL_PROGRAM_SHA256'],
    'session_script_sha256':hashlib.sha256((args.output/'runner.py').read_bytes()).hexdigest(),
    'commands':[],'state':'preflight'}

def save():
    (args.output/'session.json').write_text(json.dumps(state,indent=2)+'\n')

def command(argv,name,require=True):
    global needs_recovery
    path=args.output/(name+'.log')
    with path.open('w') as stream:
        result=subprocess.run(list(map(str,argv)),env=env,stdout=stream,stderr=subprocess.STDOUT,text=True)
    result.stdout=path.read_text(errors='replace')
    state['commands'].append({'argv':list(map(str,argv)),'log':path.name,'rc':result.returncode});save()
    print(name,'rc='+str(result.returncode),flush=True)
    if result.returncode==75 or 'ACTIVE_RUNNER' in result.stdout:
        needs_recovery=False
        raise RuntimeError('board-side runner busy; no reset performed')
    if require:result.check_returncode()
    return result

def recover(label):
    if not env.get('PYNQ_POWER_STATE_URL'):
        urls=set(re.findall(r'https?://[^\s\x27\x22]+',Path('/home/coyang/power_cycle.sh').read_text()))
        assert len(urls)==1,'cannot resolve local power controller'
        env['PYNQ_POWER_STATE_URL']=urls.pop()
    command([scripts/'power_cycle_pynq.sh',args.host],label+'-power')
    command([scripts/'wait_pynq_ready.sh',args.host],label+'-ready')
    # This board's boot service can restore its default overlay files. Stage
    # the pinned package after boot, then verify the actually loaded hash.
    command([scripts/'stage_pynq_artifacts.sh',package,args.host,item['nbf'],control],label+'-stage')
    command([scripts/'load_pynq_overlay.sh',args.host],label+'-overlay')

def run(image,label,shutdown=False):
    global needs_recovery
    needs_recovery=True
    result=command([scripts/'run_pynq_serial.sh',args.host,image],label,False)
    if result.returncode==75 or 'ACTIVE_RUNNER' in result.stdout:
        # A board-side ownership conflict must never reset another runner.
        needs_recovery=False
        raise RuntimeError('board-side runner busy; no reset performed')
    started=re.search(r'RUNNER_STARTED_PID=\d+ LOG=(/home/xilinx/bp-logs/[\w.-]+\.log)',result.stdout)
    if started:
        state['target_started']=True;save()
        command(['scp','-o','BatchMode=yes',args.host+':'+started[1],args.output/(label+'-raw.log')],label+'-fetch')
    result.check_returncode()
    assert started and 'RUNNER_EXIT=0' in result.stdout
    assert re.search(r'CORE(?:\[0\])?\s+PASS',result.stdout),'missing physical core PASS'
    needs_recovery=shutdown
    return args.output/(label+'-raw.log')

# The user requires the existing inode, held through staging, all tests and
# recovery. The maintained helpers separately retain their board-side run lock.
with open(state['lock'],'rb') as reservation:
    try:fcntl.flock(reservation,fcntl.LOCK_EX|fcntl.LOCK_NB)
    except BlockingIOError:
        if not args.wait_for_board:
            print('BOARD_BUSY: no board interaction occurred; continue offline',flush=True)
            raise SystemExit(75)
        state['state']='waiting';save()
        print('BOARD_WAITING: queued on existing session lock; no board interaction',flush=True)
        fcntl.flock(reservation,fcntl.LOCK_EX)
    state['state']='reserved';save();print('SESSION_RESERVED',flush=True)
    needs_recovery=False
    try:
        command([scripts/'stage_pynq_artifacts.sh',package,args.host,item['nbf'],control],'stage')
        # A fresh physical session starts with known PL/DDR state.
        needs_recovery=True
        recover('initial')
        run(control,'control-before')
        raw=run(item['nbf'],'application',shutdown=True)
        rows=check(raw,args.trial,True,manifest.get('persistent',False))
        (args.output/'application.json').write_text(json.dumps(rows,indent=2)+'\n')
        state['accepted_jobs']=len(rows)
        state['accepted_requests']=sum(row['phase'].get('requests',1) for row in rows);save()
        # The OS finishes through SBI shutdown. Recover under this same lease
        # even after a passing application, then prove the board control works.
        recover('final');needs_recovery=False
        run(control,'control-after')
        state['state']='passed'
    except BaseException as error:
        state['state']='failed';state['error']=str(error)
        if needs_recovery:
            try:
                recover('failure');state['recovered']=True
            except BaseException as recovery_error:state['recovery_error']=str(recovery_error)
        raise
    finally:
        state['released']=datetime.now(timezone.utc).isoformat();save()
        print('SESSION_RELEASED',state['state'],flush=True)
