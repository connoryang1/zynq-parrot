"""Estimate net binding cost and per-call saving using only the two endpoint schedules."""
import csv
from pathlib import Path
from statistics import median

here = Path(__file__).resolve().parent
with (here.parent / "comparison.csv").open() as f:
    rows = list(csv.DictReader(f))
fits = {}
with (here/"interpolation.csv").open("w") as f:
    out = csv.writer(f, lineterminator="\n")
    out.writerow(("boot","pass","keys_per_call","keys_per_binding","net_binding_cost","per_call_saving",
                  "predicted_extra_cycles","measured_extra_cycles","error_percent_of_ipc"))
    for boot, direction, batch in sorted({(r["boot"], r["pass"], int(r["batch"])) for r in rows}):
        points = {int(r["interval"]): r for r in rows if
                  (r["boot"],r["pass"],int(r["batch"])) == (boot,direction,batch)}
        gap = {n: int(r["protected_cycles"])-int(r["ipc_cycles"]) for n,r in points.items()}
        cost = (gap[4]-gap[32])/(16-2)
        saving = (2*cost-gap[32])/(64/batch)
        fits.setdefault(batch, []).append((cost,saving))
        for n in (8,16):
            pred = (64/n)*cost - (64/batch)*saving
            out.writerow((boot,direction,batch,n,round(cost,3),round(saving,3),round(pred,2),
                          gap[n],round(100*(pred-gap[n])/int(points[n]["ipc_cycles"]),3)))
with (here/"forecast.csv").open("w") as f:
    out = csv.writer(f, lineterminator="\n")
    out.writerow(("keys_per_call","calls_per_binding","bindings","predicted_extra_cycles","predicted_winner"))
    for batch, pairs in sorted(fits.items()):
        for calls in (6,7,8,9):
            predicted = median(8*(cost-calls*saving) for cost,saving in pairs)
            out.writerow((batch,calls,8,round(predicted,2),"IPC" if predicted>0 else "protected"))
