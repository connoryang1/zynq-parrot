"""Read placed utilization and routed timing from the two retained Vivado summaries."""
from pathlib import Path
import re

folder = Path(__file__).resolve().parent
resources = ("Slice LUTs", "Slice Registers", "Block RAM Tile", "DSPs")


def read_report(name):
    text = (folder / f"{name}-vivado.txt").read_text()
    rows = {}
    for resource in resources:
        matches = re.findall(r"^\|\s*" + re.escape(resource)
                             + r"\s*\|\s*(\d+)\s*\|\s*0\s*\|\s*0\s*\|\s*(\d+)\s*\|", text, re.M)
        if len(set(matches)) != 1:
            raise ValueError(f"missing or inconsistent {resource} in {name}")
        rows[resource] = tuple(map(int, matches[0]))
    # Vivado's twelve fields cover setup, hold and pulse-width checks.
    timing = text.split("TPWS Total Endpoints", 1)[1].split("\n", 2)[2].splitlines()[0].split()
    if len(timing) != 12 or any(int(timing[i]) != 0 for i in (2, 6, 10)):
        raise ValueError(f"incomplete timing closure in {name}")
    return rows, tuple(float(timing[i]) for i in (0, 4))


control, control_slack = read_report("contexts")
protected, protected_slack = read_report("protected")
for resource in resources:
    base, capacity = control[resource]
    used, rpc_capacity = protected[resource]
    if capacity != rpc_capacity:
        raise ValueError(f"device capacity mismatch for {resource}")
    print(f"{resource}: {base} -> {used} of {capacity}, {used - base:+d}, {capacity - used} free")
print(f"Setup/hold slack in ns: {control_slack} (contexts), {protected_slack} (protected)")
