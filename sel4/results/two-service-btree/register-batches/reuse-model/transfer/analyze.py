"""Test the eight-call index rule and fit a separate two-point model on each workload."""
import csv
import sys
from collections import defaultdict
from pathlib import Path
from statistics import median

results = Path(__file__).resolve().parents[4]
index = results / "kvapp-request-size/four-key-copied/register-ipc/shared-page/matched/renewal/comparison.csv"
udp = results / "network-packet-costs/bursts/reuse/cycles.csv"

out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("workload", "boot", "pass", "calls", "bindings", "role", "ipc_cycles", "measured_extra",
              "eight_call_route", "local_break_even_calls", "local_predicted_extra", "other_boots_predicted_extra"))
for workload, path in (("shared-page index", index), ("UDP", udp)):
    groups = defaultdict(dict)
    with path.open() as source:
        for row in csv.DictReader(source):
            if workload == "UDP":
                calls = int(row["packets_per_transport"]) // 16
                bindings, rem = divmod(calls, int(row["calls_per_binding"]))
                assert not rem
                ipc, rpc = int(row["ipc_elapsed"]), int(row["protected_elapsed"])
            else:
                calls, bindings = 64, int(row["renewals"])
                if not bindings:  # Prebound reference has no establishment cost.
                    continue
                ipc, rpc = float(row["ipc_cycles"]), int(row["rpc_cycles"])
            group = groups[row["boot"], row.get("pass", "pooled"), calls]
            assert bindings not in group
            group[bindings] = ipc, rpc - ipc
    fits = {}
    for group_key, samples in groups.items():
        calls = group_key[2]
        lo, hi = min(samples), max(samples)
        cost = (samples[hi][1] - samples[lo][1]) / (hi - lo)
        saving = (lo * cost - samples[lo][1]) / calls
        assert cost > 0 and saving > 0
        fits[group_key] = (cost, saving)
    for (boot, direction, calls), samples in groups.items():
        lo, hi = min(samples), max(samples)
        cost, saving = fits[boot, direction, calls]
        training = [fit for key, fit in fits.items() if key[0] != boot]
        for bindings, (ipc, extra) in sorted(samples.items()):
            other = median(bindings * c - calls * s for c, s in training)
            prediction = bindings * cost - calls * saving
            out.writerow((workload, boot, direction, calls, bindings,
                          "fit" if bindings in (lo, hi) else "intermediate", ipc, extra,
                          "protected" if calls >= 8 * bindings else "IPC",
                          round(cost / saving, 4), round(prediction, 2), round(other, 2)))
