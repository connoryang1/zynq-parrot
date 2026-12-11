"""Audit the context-selection CSR and return paths in an RV64 seL4 kernel ELF."""
import hashlib
import re
import subprocess
import sys
from pathlib import Path

objdump, elf = sys.argv[1:]
text = subprocess.check_output([objdump, "-d", elf], text=True)
returns = []
selects = []
function = None
for line in text.splitlines():
    label = re.match(r"^[a-f0-9]+ <([^>]+)>:", line)
    if label:
        function = label[1]
    insn = re.match(r"^\s*([a-f0-9]+):\s+([a-f0-9]{8})\s", line)
    if not insn:
        continue
    word = int(insn[2], 16)
    if word == 0x10200073:
        returns.append((insn[1], function))
    if word & 0x7f == 0x73 and word >> 20 == 0x800:
        kind, source = (word >> 12) & 7, (word >> 15) & 31
        if kind in (1, 5) or (kind in (2, 3, 6, 7) and source):
            selects.append(insn[1])
if not returns or selects:
    raise ValueError(f"unexpected kernel: sret={returns}, context writes={selects}")
print("kernel SHA-256", hashlib.sha256(Path(elf).read_bytes()).hexdigest())
print("static ordinary context-selector writes", len(selects))
for address, name in returns:
    print("sret", address, name)
