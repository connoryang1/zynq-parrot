"""Score frozen transport choices against both fixed paths on the prospective FPGA schedules."""
import csv
from collections import defaultdict
from pathlib import Path
import sys

index = Path(__file__).resolve().parent
udp = index.parents[2] / "network-packet-costs/bursts/reuse/crossover"


def read(path):
    with path.open() as stream:
        return list(csv.DictReader(stream))


out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("workload", "boot", "schedule_pairs", "wrong_choices", "chosen_cycles",
              "best_observed_cycles", "always_ipc_cycles", "always_protected_cycles",
              "worst_choice_penalty_percent"))
for workload, folder in (("index", index), ("udp", udp)):
    is_index = workload == "index"
    forecasts = {}
    for row in read(folder / "forecast.csv"):
        key = (int(row.get("keys_per_call", 16)), int(row["calls_per_binding"]))
        winner = row["predicted_winner" if is_index else "winner"]
        assert key not in forecasts and winner in ("IPC", "protected")
        forecasts[key] = winner
    assert len(forecasts) == (8 if is_index else 4)
    boots = defaultdict(dict)
    for row in read(folder / ("measured.csv" if is_index else "cycles.csv")):
        key = (int(row.get("batch", 16)), int(row["calls_per_binding"]))
        trial = (key, int(row.get("pass", 0)))
        boot = boots[row["boot"]]
        assert trial not in boot
        costs = [int(row[field]) for field in (("ipc_cycles", "protected_cycles") if is_index
                                               else ("ipc_elapsed", "protected_elapsed"))]
        assert min(costs) > 0
        selected = costs[int(forecasts[key] == "protected")]
        boot[trial] = (selected, min(costs), *costs)
    assert len(boots) == 3
    for name, samples in sorted(boots.items()):
        assert set(samples) == {(key, trial) for key in forecasts for trial in range(2 if is_index else 1)}
        chosen, best, ipc, protected = zip(*samples.values())
        penalties = [100 * (c - b) / b for c, b in zip(chosen, best)]
        out.writerow((workload, name, len(chosen), sum(c > b for c, b in zip(chosen, best)),
                      sum(chosen), sum(best), sum(ipc), sum(protected), f"{max(penalties):.4f}"))
