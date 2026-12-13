"""Summarize verified Graphite trial and upstream fixture transcripts from clocked-board.py."""
import argparse
import json
import re
import statistics
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("logs", type=Path)
args = parser.parse_args()
board = (args.logs / "board.log").read_text()
bitstream = "4aa9b7981589060eddddd356421e6ac8d1ba84baa75167c7e75ad67ac02b657a"
if f"BOARD_BIT_SHA256={bitstream}" not in board or "\n50.0\n" not in board:
    raise SystemExit("R3 bitstream and 50 MHz input clock must be verified")
reference = json.loads((Path(__file__).parent / "results/trials.json").read_text())
warm = []
for name in ("trial1", "trial2", "trial3", "general1", "piglatin1", "padauk1"):
    text = (args.logs / (name + ".log")).read_text()
    if (f"RUN {name} rc=0" not in board or "[BSG-PASS] Graphite glyphs and positions" not in text
            or "CORE PASS" not in text or "BSG PASS" not in text or "CORE FAIL" in text):
        raise SystemExit(f"{name}: missing success verdict")
    rows = set(re.findall(r"GRAPHITE report (.*?) separated/revoke (.*?) trap (.*)", text))
    if len(rows) != 1:
        raise SystemExit(f"{name}: inconsistent reports")
    values, separation, trap = rows.pop()
    v = [int(word, 16) for word in values.split()]
    if (len(v) != 32 or v[0] != 0x4752415048495445 or any(v[4:6]) or not v[6]
            or not all(v[8:29]) or separation.strip() != "0x00000000000000010x0000000000000000"
            or trap.strip() != "0x0000000000000000"*3):
        raise SystemExit(f"{name}: invalid protected execution")
    if name.startswith("trial"):
        if (v[2], v[3], v[6], v[7]) != (21, 12, 739, 21):
            raise SystemExit(f"{name}: paragraph workload changed")
        warm.append(statistics.median(v[9:29])/20000)
    print(f"{name}: verified {v[6]} glyphs per call, 21 calls")
ms = statistics.median(warm)
rlbox = statistics.median(statistics.median(t["shape"][1:]) for t in reference["rlbox_browser_tables"])/1e6
previous = statistics.median(statistics.median(t["shape"][1:]) for t in reference["protected"])/20000
print(f"Warm protected ms: {ms:.3f} (trials: {', '.join(f'{t:.3f}' for t in warm)})")
print(f"Change from earlier protected median: {(ms/previous-1)*100:+.2f}%")
print(f"Earlier measured browser-style RLBox median / checked protected median: {rlbox/ms:.3f}x")
