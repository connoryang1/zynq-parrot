"""Compare the committed pooled-cycle forecasts with three complete guest boots."""
import csv
import sys
from pathlib import Path
from statistics import median

here = Path(__file__).resolve().parent
with (here / "forecast.csv").open() as src:
    forecasts = list(csv.DictReader(src))
with (here / "cycles.csv").open() as src:
    measurements = list(csv.DictReader(src))
if {(int(r["calls_per_binding"]), r["boot"]) for r in measurements} != {
        (interval, f"cross{boot}") for interval in (4, 5, 6, 10) for boot in (1, 2, 3)
} or len(measurements) != 12:
    raise ValueError("Missing or repeated boot/interval measurement")
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("calls_per_binding", "forecast_extra", "median_extra", "ipc_wins", "protected_wins",
              "median_percent_saved", "min_percent_saved", "max_percent_saved"))
for forecast in forecasts:
    interval = forecast["calls_per_binding"]
    group = [r for r in measurements if r["calls_per_binding"] == interval]
    assert all(int(r["packets_per_transport"]) == 16 * int(forecast["pooled_calls"]) for r in group)
    extra = [int(r["protected_elapsed"]) - int(r["ipc_elapsed"]) for r in group]
    saved = [float(r["protected_percent_saved"]) for r in group]
    out.writerow((interval, forecast["predicted_extra_cycles"], median(extra), sum(x > 0 for x in extra),
                  sum(x < 0 for x in extra), median(saved), min(saved), max(saved)))
