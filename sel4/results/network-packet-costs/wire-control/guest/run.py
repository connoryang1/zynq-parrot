"""Run the four-packet smoke test with the shared board runner and guest NBF."""
import argparse
import base64
import os
from pathlib import Path
import secrets
import shlex
import subprocess
import tempfile

here = Path(__file__).resolve().parent
repo = next(p for p in here.parents if (p / 'scripts/sel4/board_run_sel4.sh').is_file())
arg = argparse.ArgumentParser(description=__doc__)
for name in ('output', 'package', 'bit_sha', 'guest_nbf', 'host_workload_so', 'serial_runner'):
    arg.add_argument(name)
args = arg.parse_args()
out = Path(args.output).resolve()
out.mkdir(parents=True, exist_ok=True)
token = secrets.token_hex(12)
remote = '/tmp/rpc-bridge-' + token
source = base64.b64encode((here / 'live_bridge.py').read_bytes()).decode()
host = os.environ.get('PYNQ_HOST', 'xilinx@192.168.4.35')
quote = shlex.quote

def adapt(source_file, target, marker, replacement):
    text = Path(source_file).read_text()
    if text.count(marker) != 1:
        raise RuntimeError('unexpected runner layout at ' + marker)
    target.write_text(text.replace(marker, replacement))
    target.chmod(0o700)

with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    serial = tmp / 'serial.sh'
    launch = '  /usr/bin/script -qef -c "$command_text" "$log" </dev/null'
    prelude = f'''  umask 077
  mkdir {remote}
  trap 'rm -f {remote}/live_bridge.py {remote}/port {remote}/port.tmp && rmdir {remote}' EXIT
  printf %s {source} | base64 -d >{remote}/live_bridge.py
  read -r client peerport localaddr localport <<<"$SSH_CONNECTION"
  command_text="python3 -u {remote}/live_bridge.py {token} $localaddr $client {remote}/port $command_text"
'''
    adapt(args.serial_runner, serial, launch, prelude + launch)
    wrapper = tmp / 'client-and-runner.sh'
    client = ['python3', str(here/'live_client.py'), host, token, remote,
              str(Path(args.host_workload_so).resolve())]
    wrapper.write_text('#!/bin/bash\n' + shlex.join(client) + ' >' +
                       quote(str(out/'client.log')) + ' 2>&1 &\nclient=$!\n' +
                       quote(str(serial)) + ' "$@"\nstatus=$?\nwait "$client" || exit 1\nexit "$status"\n')
    wrapper.chmod(0o700)
    board = tmp / 'board.sh'
    adapt(repo/'scripts/sel4/board_run_sel4.sh', board, '"$S/run_pynq_serial.sh"', quote(str(wrapper)))
    subprocess.run([str(board), str(out), args.package, args.bit_sha, args.guest_nbf], check=True)
