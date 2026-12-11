"""Generate C input and independent hourly maxima from the pinned GeoJSON records."""
import json
from pathlib import Path

lines = Path(__file__).with_name("events.ndjson").read_text().splitlines()
assert len(lines) == 64
assert len({json.loads(line)["id"] for line in lines}) == len(lines)
print("static const char *const records[] = {")
peak = [0] * 24
for line in lines:
    event = json.loads(line)["properties"]
    hour = (event["time"] - 1704067200000) // 3600000
    assert 0 <= hour < 24 and 0 <= event["sig"] < 2**32
    peak[hour] = max(peak[hour], event["sig"])
    print(json.dumps(line + "\n") + ",")
print("};")
print("static const unsigned expected_peak[] = {" + ",".join(map(str, peak)) + "};")
print("static const event_value expected_events[] = {")
for line in lines:
    event = json.loads(line)["properties"]
    print("{UINT64_C(%d), %d}," % (event["time"], event["sig"]))
print("};")
