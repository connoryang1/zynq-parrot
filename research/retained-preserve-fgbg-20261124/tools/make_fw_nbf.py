#!/usr/bin/env python3
"""Build a Linux NBF with a rebuilt OpenSBI (e.g. a larger I-prefix table):
start from the accepted kernel29 NBF, splice in a kernel binary (same payload
size), and replace only the firmware-region memory records (below the 0x80200000
kernel base) with those of the new fw_payload ELF. Config writes and ordering
stay as accepted. The new firmware must carry the timer64 fix in source (the
binary timer patch addresses do not apply to a rebuilt OpenSBI).
Usage: tools/make_fw_nbf.py <fw_payload.elf> <vmlinux.bin> <out.nbf>"""
import re, subprocess, sys, tempfile
from pathlib import Path
sys.path.insert(0, '/home/coyang/zynq-parrot-linux-capacity/linux-tests')
from splice_linux_kernel_nbf import splice
BASE = Path('/home/coyang/kernel29-artifacts-restored/linux-retained-control29-accepted-rootfs-mem46-shell.nbf')
BASE_KERNEL = Path('/home/coyang/kernel29-artifacts-restored/vmlinux.bin')
OBJCOPY = '/home/jhumphri/black-parrot-sdk/install/bin/riscv64-unknown-linux-gnu-objcopy'
NBF_PY = '/home/coyang/zynq-parrot/import/black-parrot/bp_common/software/py/nbf.py'
REC = re.compile(r'^0[23]_([0-9a-fA-F]{16})_')
fw_elf, kbin, out = map(Path, sys.argv[1:4])
with tempfile.TemporaryDirectory(dir='/run/user/1001') as t:
    t = Path(t)
    splice(BASE, BASE_KERNEL, kbin, t / 'k.nbf', 0x80200000)
    subprocess.run([OBJCOPY, '-O', 'verilog', str(fw_elf), str(t / 'fw.mem')], check=True)
    mem = (t / 'fw.mem').read_text().replace('@8', '@0')
    (t / 'fw.mem').write_text(mem)
    fwnbf = subprocess.run(['python3', NBF_PY, '--skip_zeros', '--config', '--mem', str(t / 'fw.mem'), '--ncpus', '1'],
                           capture_output=True, text=True, check=True).stdout.splitlines()
    def in_fw(l):
        m = REC.match(l)
        return bool(m) and 0x80000000 <= int(m.group(1), 16) < 0x80200000
    new_fw = [l for l in fwnbf if in_fw(l)]
    lines = (t / 'k.nbf').read_text().splitlines()
    first = next(i for i, l in enumerate(lines) if in_fw(l))
    kept = [l for l in lines if not in_fw(l)]
    result = kept[:first] + new_fw + kept[first:]
    out.write_text('\n'.join(result) + '\n')
    print('firmware records: base', sum(map(in_fw, lines)), 'new', len(new_fw), 'total lines', len(result))
