#!/usr/bin/env python3
"""Remap an icache_prefix.h (entries annotated /* symbol+offset */, as written
by gen_measured_prefix.py) onto another kernel build by symbol + offset, so a
measured table survives kernel rebuilds. Duplicate lines are dropped.
Usage: remap_prefix.py <in.h> <new System.map> <out.h>"""
import re, sys
KB_P, KB_V = 0x80200000, 0xffffffff80000000
src, mapf, out = sys.argv[1:4]
addr = {}
for l in open(mapf):
    p = l.split()
    if len(p) >= 3 and p[1] in "tT": addr.setdefault(p[2], int(p[0], 16))
ents, miss = [], 0
for l in open(src):
    f = re.search(r"0x([0-9a-f]+)UL, /\* None \*/", l)
    if f and 0x80000000 <= int(f.group(1), 16) < 0x80040000:
        a = int(f.group(1), 16)  # OpenSBI firmware line: fixed address, kept as is
        if a not in [e for e, _ in ents]: ents.append((a, "None"))
        continue
    m = re.search(r"0x[0-9a-f]+UL, /\* (\S+)\+(0x[0-9a-f]+) \*/", l)
    if not m: continue
    s, off = m.group(1), int(m.group(2), 16)
    if s not in addr: miss += 1; continue
    a = (addr[s] + off - KB_V + KB_P) & ~63
    if a not in [e for e, _ in ents]: ents.append((a, f"{s}+{off:#x}"))
with open(out, "w") as f:
    f.write(f"/* Remapped by remap_prefix.py from {src} onto {mapf}: {len(ents)} lines. */\n")
    f.write("#ifndef BP_ICACHE_PREFIX_H\n#define BP_ICACHE_PREFIX_H\n\n")
    f.write(f"#define BP_ICACHE_PREFIX_COUNT {len(ents)}U\nstatic const unsigned long bp_icache_prefix[BP_ICACHE_PREFIX_COUNT] = {{\n")
    for a, c in ents: f.write(f"    0x{a:016x}UL, /* {c} */\n")
    f.write("};\n\n#endif\n")
print(f"remapped {len(ents)} lines, {miss} symbols missing")
