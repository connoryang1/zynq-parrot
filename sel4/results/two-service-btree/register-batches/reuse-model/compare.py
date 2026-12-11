"""Compare the frozen forecasts with six paired observations per schedule."""
import csv
from pathlib import Path
from statistics import median
import sys

folder = Path(__file__).resolve().parent
with (folder / "forecast.csv").open() as f:
    forecasts = list(csv.DictReader(f))
with (folder / "measured.csv").open() as f:
    measured = list(csv.DictReader(f))
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("keys_per_call", "calls_per_binding", "predicted_extra_cycles", "median_extra_cycles",
              "median_error_percent_of_ipc", "median_ipc_over_protected", "protected_wins", "pairs"))
for forecast in forecasts:
    batch, calls = forecast["keys_per_call"], forecast["calls_per_binding"]
    pred = float(forecast["predicted_extra_cycles"])
    pairs = [r for r in measured if (r["batch"],r["calls_per_binding"]) == (batch,calls)]
    assert len(pairs) == len({(r["boot"],r["pass"]) for r in pairs}) == 6
    ipc = [int(r["ipc_cycles"]) for r in pairs]
    rpc = [int(r["protected_cycles"]) for r in pairs]
    gaps = [h-s for h,s in zip(rpc,ipc)]
    out.writerow((batch,calls,pred,median(gaps),round(median(100*(pred-g)/s for g,s in zip(gaps,ipc)),3),
                  round(median(s/h for s,h in zip(ipc,rpc)),5),sum(g<0 for g in gaps),len(gaps)))
