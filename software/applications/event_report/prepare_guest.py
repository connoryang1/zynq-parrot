"""Add the event workload to a freshly configured offline public-API r3 carrier."""
import argparse
from pathlib import Path
import subprocess
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("checkout", type=Path)
parser.add_argument("generated", type=Path)
parser.add_argument("--reports", type=int, choices=(1, 8), default=1, help="reports per worker lifetime")
parser.add_argument("--distinct-days", action="store_true", help="use eight different daily reports")
args = parser.parse_args()
if args.distinct_days and args.reports != 8:
    parser.error("--distinct-days requires --reports 8")
app = Path(__file__).resolve().parent
guest = args.checkout.resolve() / "projects/sel4test/apps/sel4test-tests"
cmake = guest / "CMakeLists.txt"
text = cmake.read_text()
source = str(app.parent / "json_quote/plugin.c")
if text.count(source) != 2 or "PRPC_JSON_OFFLINE_BATCHES=1" not in text:
    parser.error("expected a freshly configured offline JSON guest")
generated = args.generated.resolve()
generated.mkdir(parents=True, exist_ok=True)
with (generated / "event_fixtures.h").open("w") as f:
    subprocess.run([sys.executable, app / "fixtures.py"] + (["--distinct-days"] if args.distinct_days else []), stdout=f, check=True)
subprocess.run(["patch", "-p1", "-i", str(app / "guest.patch")], cwd=guest, check=True)
text = text.replace(source, str(app / "plugin.c"))
text += f'\ntarget_sources(sel4test-tests PRIVATE "{app}/report.c")\n'
text += f'target_include_directories(sel4test-tests PRIVATE "{app}" "{generated}")\n'
text += f'target_compile_definitions(sel4test-tests PRIVATE EVENT_REPORTS={args.reports} EVENT_DISTINCT_DAYS={int(args.distinct_days)})\n'
cmake.write_text(text)
