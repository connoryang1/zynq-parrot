"""Compare complete, output-checked multi-get runs at identical four-key batching."""
import sys
from pathlib import Path
from statistics import mean

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from summarize import read_boot, TOTAL

for filename in sys.argv[1:]:
    path = Path(filename)
    text = path.read_text().split("RUNNER_EXIT=", 1)[0]
    if "Test suite passed." not in text or "Test suite failed." in text:
        raise ValueError("missing successful suite")
    totals = TOTAL.findall(text)
    if {checksum for _, checksum, _ in totals} != {"0xc847fc939ad9c437"}:
        raise ValueError("wrong stream checksum")
    sequence = [name for name, _, _ in totals]
    ipc = ("chunk4-ipc-a", "chunk4-ipc-b")
    ordered = ("ordered-copied-a", "ordered-copied-b")
    additional = ["batched-ipc-b", "copied-chunk4", *ipc]
    if any(p in sequence for p in ordered):
        i = sequence.index(ipc[0])
        if sequence[i:i + 4] != [ipc[0], *ordered, ipc[1]]:
            raise ValueError("mismatched execution order")
        additional.extend(ordered)
    data = read_boot(path, additional_paths=additional)
    def cycles(name):
        return sum(data[name].values())
    ordinary = [cycles(p) for p in ipc]
    print(f"{path.name} IPC={ordinary} late_copied={cycles('copied-chunk4')} "
          f"ipc_over_late_copied={mean(ordinary) / cycles('copied-chunk4'):.5f}")
    if ordered[0] in data:
        protected = [cycles(p) for p in ordered]
        print(f"  bracketed_copied={protected} paired={ordinary[0]/protected[0]:.5f},"
              f"{ordinary[1]/protected[1]:.5f} combined={sum(ordinary)/sum(protected):.5f}")

        for label, sizes in (("one transfer", range(1, 5)), ("two transfers", range(5, 9))):
            ipc_cycles, rpc_cycles = (
                sum(data[pass_name][size] for pass_name in passes for size in sizes)
                for passes in (ipc, ordered))
            requests = 2 * len(sizes) * 8  # two passes, eight timed requests per size
            print(f"  {label}: IPC/RPC={ipc_cycles/rpc_cycles:.5f} "
                  f"cycles_saved_per_request={(ipc_cycles-rpc_cycles)/requests:.1f}")
        for size in range(1, 9):
            ipc_cycles = sum(data[name][size] for name in ipc)
            rpc_cycles = sum(data[name][size] for name in ordered)
            print(f"  keys={size}: IPC/RPC={ipc_cycles/rpc_cycles:.5f}")
