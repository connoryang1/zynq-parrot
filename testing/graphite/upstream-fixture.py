"""Prepare one supported upstream font/text pair and verify its expected glyph IDs."""
import argparse
import re
import struct
import subprocess
from pathlib import Path

ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("source", type=Path, help="Graphite 1.3.15 source directory")
ap.add_argument("reference", type=Path, help="native reference executable")
ap.add_argument("case", choices=["general1", "piglatin1", "padauk1"])
ap.add_argument("out", type=Path)
args = ap.parse_args()
tests = args.source.resolve() / "tests"
entry = re.search(r"^fonttest\(" + args.case + r" ([^ ]+) ([0-9A-Fa-f ]+)\)$",
                  (tests / "CMakeLists.txt").read_text(), re.M)
if not entry:
    raise SystemExit("Expected an ordinary upstream fonttest without special options")
out = args.out.resolve()
out.mkdir(parents=True, exist_ok=True)
font = tests / "fonts" / entry[1]
text = out / "text"
glyphs = out / "glyphs"
text.write_bytes("".join(chr(int(v, 16)) for v in entry[2].split()).encode("utf-16le"))
with (out / "reference.log").open("w") as log:
    subprocess.run([args.reference.resolve(), font, text, glyphs], stdout=log, check=True)
standard = (tests / "standards" / (args.case + ".log")).read_text()
expected = [int(v) for v in re.findall(r"^\d+\s+(\d+)\s+-?\d+@", standard, re.M)]
actual = [g[0] for g in struct.iter_unpack("<Iff", glyphs.read_bytes())]
if not expected or actual != expected:
    raise SystemExit("Native glyph sequence differs from upstream standard")
print(font)
