"""Generate report inputs and independent oracles for each pinned UTC day."""
import argparse
import gzip
import json
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--distinct-days", action="store_true")
args = parser.parse_args()
app = Path(__file__).resolve().parent
lines = (app / "events.ndjson").read_text().splitlines()
if args.distinct_days:
    lines.extend(gzip.decompress((app / "events-jan02-08.ndjson.gz").read_bytes()).decode().splitlines())
events = [json.loads(line) for line in lines]
assert len(lines) == (512 if args.distinct_days else 64)
assert len({event["id"] for event in events}) == len(lines)
print("static const char *const records[] = {")
for line in lines:
    print(json.dumps(line + "\n") + ",")
print("};")
print("static const unsigned expected_peak[][24] = {")
for day in range(len(events) // 64):
    peak = [0] * 24
    for i in range(day * 64, (day + 1) * 64):
        event = events[i]["properties"]
        hour = (event["time"] - (1704067200000 + day * 86400000)) // 3600000
        assert 0 <= hour < 24 and 0 <= event["sig"] < 2**32
        peak[hour] = max(peak[hour], event["sig"])
        if i % 2 == 0:
            assert len(lines[i]) + len(lines[i+1]) + 2 <= 1536
    print("{" + ",".join(map(str, peak)) + "},")
print("};")
print("static const event_value expected_events[] = {")
for event in events:
    props = event["properties"]
    print("{UINT64_C(%d), %d}," % (props["time"], props["sig"]))
print("};")
