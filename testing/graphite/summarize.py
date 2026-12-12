"""Verify and summarize the shape timings retained in results/trials.json."""
import json
import statistics as stats
import sys
from pathlib import Path

filename = Path(sys.argv[1]) if len(sys.argv) == 2 else Path(__file__).with_name("results") / "trials.json"
data = json.loads(filename.read_text())
assert data["bitstream_sha256"] == "4aa9b7981589060eddddd356421e6ac8d1ba84baa75167c7e75ad67ac02b657a"
assert data["core_mhz"] == 20
assert data["oracle_sha256"] == "741bc14b3109b58c61f66c970d898ffc17b04edb92f658373e9089586bb53aa2"
def check_transcript(name, index, trial):
    path = filename.parent / (name + ".log")
    lines = path.read_text().splitlines()
    if name == "protected":
        rows = [line for line in lines if "GRAPHITE report" in line]
        assert len(rows) == 3 and lines.count("[BSG-PASS] Graphite glyphs and positions") == 3
        values, verdict = rows[index].split(" separated/revoke ")
        assert verdict == "0x00000000000000010x0000000000000000 trap " + "0x0000000000000000"*3
        v = [int(word, 16) for word in values.split("GRAPHITE report ")[1].split()]
        assert v[0] == 0x4752415048495445 and v[4:6] == [0, 0]
        assert v[1:4] == [trial["open"], trial["setup_fetches"], trial["tables"]]
        assert v[6] == trial["glyphs"] and v[7]-v[2] == trial["shape_fetches"]
        assert v[8:29] == trial["shape"]
    else:
        start = lines.index(f"FGBG_CASE_BEGIN {index}")
        stop = lines.index(f"FGBG_CASE_EXIT {index} rc=0", start)
        body = lines[start:stop]
        assert "GRAPHITE_RLBOX_PASS" in body
        assert f'create,{trial["create"]}' in body
        assert f'open,{trial["open"]},{trial["setup_fetches"]},{trial["tables"]}' in body
        expected = [f'shape,{v},0,{trial["glyphs"]}' for v in trial["shape"]]
        assert [line for line in body if line.startswith("shape,")] == expected
        if name == "rlbox_browser_tables":
            assert "release_callbacks,4,0,8" in body

measures = {}
for name in ("protected", "rlbox_browser_tables", "rlbox_chunked"):
    trials = data[name]
    assert len(trials) == 3
    fields = {"open": [], "first": [], "warm": []}
    for i, trial in enumerate(trials):
        check_transcript(name, i, trial)
        assert trial["verified"] and trial["glyphs"] == 739
        assert (trial["tables"], trial["setup_fetches"], trial["shape_fetches"]) == (12, 12 if name == "rlbox_browser_tables" else 21, 0)
        if name == "rlbox_browser_tables":
            assert trial["releases_open_shape_close"] == [4, 0, 8]
        raw = trial["shape"]
        assert len(raw) == 21 and all(x > 0 for x in raw)
        # Protected CSR units are cycles. Linux CLOCK_MONOTONIC units are ns.
        per_ms = data["core_mhz"] * 1000 if name == "protected" else 1_000_000
        fields["open"].append(trial["open"]/per_ms)
        fields["first"].append(raw[0]/per_ms)
        fields["warm"].append(stats.median(raw[1:])/per_ms)
    measures[name] = {k: stats.median(v) for k, v in fields.items()}
    print(name, "median ms across trials", measures[name])
    print(name, "warm ms per trial", fields["warm"])
for field in ("open", "first", "warm"):
    print(field, "RLBox time / protected time", measures["rlbox_browser_tables"][field] / measures["protected"][field])
profile = data["callback_profile"]
profile_lines = (filename.parent / "profile.log").read_text().splitlines()
assert "[BSG-PASS] Graphite glyphs and positions" in profile_lines
profile_line, = (line for line in profile_lines if "GRAPHITE report" in line)
counts = [int(word, 16) for word in profile_line.split("GRAPHITE report ")[1].split(" separated/revoke ")[0].split()]
assert counts[29] == profile["callback_cycles"] and counts[1] == profile["open_cycles"]
assert 0 < profile["callback_cycles"] < profile["open_cycles"]
print("fraction of protected open inside 21 callback round trips",
      profile["callback_cycles"]/profile["open_cycles"])
