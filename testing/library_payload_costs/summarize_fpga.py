"""Check bare-metal decoder layout trials and report boot-paired warm cycle medians."""
import argparse
import csv
import gzip
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from check_library_target import check

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("logs", nargs="+", type=Path)
parser.add_argument("--library", choices=("lz4", "zlib"), default="lz4")
args = parser.parse_args()
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(("boot", "case", "input_first_1", "output_first_1", "output_first_2",
                 "input_first_2", "cycle_reduction_percent"))
with TemporaryDirectory() as tmp:
    for log in args.logs:
        text = gzip.decompress(log.read_bytes()).decode() if log.suffix == ".gz" else log.read_text()
        transcript, marker, status = text.replace("\r", "").partition("RUNNER_EXIT=")
        if not marker or not status.startswith("0\n"):
            raise ValueError(f"incomplete runner verdict in {log}")
        path = Path(tmp) / "guest.log"
        path.write_text(transcript)
        trial = check(path, args.library, physical=True)
        if trial["config"] != (15 << 16 | 1 << 8 | 64):
            raise ValueError(f"unexpected layout guest configuration in {log}")
        cases = {}
        for row in trial["rows"]:
            cases.setdefault(row["case"], []).append(row)
        for case, rows in cases.items():
            if [row["mode"] for row in rows] != [0, 1, 2, 3]:
                raise ValueError(f"unexpected slot order in {case}")
            a, b, c, d = [row["median"] for row in rows]
            writer.writerow((log.name.split(".")[0], case, a, b, c, d,
                             round(100 * (1 - (b + c) / (a + d)), 4)))
