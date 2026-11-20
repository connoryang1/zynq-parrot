#!/usr/bin/env python3
"""Package exact U-mode ELF images and derive their page permissions."""
from pathlib import Path
import subprocess
import sys

folder = Path(sys.argv[1]).resolve()
nm = sys.argv[2]
header = ["/* Generated from the exact linked U-mode images. */"]
assembly = ['.section .data.prpc_images, "aw", @progbits']
for name in ("client", "server"):
    output = subprocess.check_output([nm, "--defined-only", str(folder / (name + ".elf"))], text=True)
    symbols = {parts[2]: int(parts[0], 16) for line in output.splitlines()
               if len(parts := line.split()) == 3}
    base = symbols["IMAGE_BASE"]
    size = (folder / (name + ".bin")).stat().st_size
    assert symbols["prpc_image_entry"] == base
    assert 0 < size <= symbols["IMAGE_LIMIT"]
    rw_offset = symbols["prpc_rw_start"] - base
    assert rw_offset % 4096 == 0 and rw_offset < size
    header += [f"#define PRPC_{name.upper()}_IMAGE_SIZE {size}u",
               f"#define PRPC_{name.upper()}_RW_OFFSET {rw_offset}u"]
    if name == "server":
        header += [f'#define PRPC_SERVER_FAULT_PC {symbols.get("prpc_target_fault", 0)}u']
    image = str(folder / (name + ".bin"))
    if '"' in image or "\n" in image:
        raise ValueError("image path cannot be represented in assembler")
    assembly += [".balign 4096", f".global prpc_{name}_image",
                 f"prpc_{name}_image:", f'.incbin "{image}"']
assembly += [".balign 4096"]
(folder / "prpc_target_metadata.h").write_text("\n".join(header) + "\n")
(folder / "images.S").write_text("\n".join(assembly) + "\n")
