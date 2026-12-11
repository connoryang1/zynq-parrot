"""Generate cycle offsets for the first 256 packets to each capture's busiest UDP/443 destination."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from capture import read_arrivals

print("static const uint32_t due_cycles[][256] = {")
for path in sys.argv[1:]:
    _, groups = read_arrivals(Path(path))
    candidates = sorted((len(times), sorted(times)) for (port, _), times in groups.items() if port == 443)
    count, times = candidates[-1]
    assert count >= 256
    # Integer rounding to the nearest cycle of the measured 12.5 MHz clock.
    offsets = [((t - times[0]) * 25 + 1) // 2 for t in times[:256]]
    print("    {")
    for i in range(0, len(offsets), 8):
        print("        " + ", ".join(map(str, offsets[i:i + 8])) + ",")
    print("    },")
print("};")
