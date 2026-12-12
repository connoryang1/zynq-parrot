"""Run the existing board harness at the Linux experiment's FPGA input clock."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

runner, *arguments = sys.argv[1:]
script = Path(runner).read_text()
hook = '"$S/load_pynq_overlay.sh" "$HOST" >> "$out/board.log" 2>&1'
clock = r'''
    local before
    before=$(ssh -o BatchMode=yes "$HOST" "sudo -n python3 -c 'from pynq.ps import Clocks; print(Clocks.fclk0_mhz)'") || return 1
    if [[ -z ${prior_clock:-} ]]; then
        [[ "$before" =~ ^[0-9]+([.][0-9]+)?$ ]] || return 1
        prior_clock=$before
        trap 'ssh -o BatchMode=yes "$HOST" "sudo -n python3 -c \"from pynq.ps import Clocks; Clocks.fclk0_mhz=$prior_clock; assert abs(Clocks.fclk0_mhz-$prior_clock)<0.1\"" || exit 1' EXIT
    fi
    ssh -o BatchMode=yes "$HOST" "sudo -n python3 -c 'from pynq.ps import Clocks; Clocks.fclk0_mhz=50.0; print(Clocks.fclk0_mhz); assert abs(Clocks.fclk0_mhz-50.0)<0.1'" >> "$out/board.log" 2>&1
'''
if script.count(hook) != 1:
    raise SystemExit("Unsupported stage/load function in board runner")
with tempfile.TemporaryDirectory() as temp:
    patched = Path(temp, "clocked-graphite.sh")
    patched.write_text(script.replace(hook, hook + " || return 1\n" + clock))
    patched.chmod(0o700)
    result = subprocess.run([patched, *arguments], env=os.environ)
sys.exit(result.returncode)
