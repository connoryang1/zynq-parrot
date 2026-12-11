"""Print paired medians for the faster tested two-record batch."""
import csv
from pathlib import Path
from statistics import median

with Path(__file__).with_name("phases.csv").open() as f:
    rows = {(int(r["rotation"]), int(r["mode"])): {k:int(v) for k,v in r.items()}
            for r in csv.DictReader(f) if r["batch"] == "2"}
if len(rows) != 18:
    raise ValueError("expected three modes in six rotations")
for r in rows.values():
    r["startup"] = sum(r[k] for k in ("configure","start","route","init"))
    r["teardown"] = sum(r[k] for k in ("close","release","destroy","caller_cleanup"))
    r["outside"] = r["startup"] + r["teardown"]
    assert r["lifetime_cycles"] == r["processing"] + r["outside"]
print("phase,direct,ipc,protected,protected_minus_direct,protected_minus_ipc")
for field in ("configure","start","route","init","startup","processing","close","release","destroy",
              "caller_cleanup","teardown","outside","lifetime_cycles"):
    d,s,h = ([rows[i,m][field] for i in range(6)] for m in (0,1,2))
    print(f"{field},{median(d)},{median(s)},{median(h)},"
          f"{median(a-b for a,b in zip(h,d))},{median(a-b for a,b in zip(h,s))}")
