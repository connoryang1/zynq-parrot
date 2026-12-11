"""Count opportunities to fill a 16-packet batch at a single destination."""
import argparse
import csv
import gzip
import struct
import sys
from collections import defaultdict
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("prefixes", type=Path, nargs="+", help="32 MiB gzip prefixes of MAWI Ethernet pcaps")
args = parser.parse_args()
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("capture", "port", "window_us", "eligible_packets", "enough_followers", "percent"))
for path in args.prefixes:
    arrivals = defaultdict(list)
    with gzip.open(path, "rb") as stream:
        header = stream.read(24)
        endian = {b"\xd4\xc3\xb2\xa1": "<", b"\xa1\xb2\xc3\xd4": ">"}[header[:4]]
        if struct.unpack_from(endian + "I", header, 20)[0] != 1:
            raise ValueError("Expected Ethernet")
        start = None
        while True:
            sec, usec, size, original = struct.unpack(endian + "IIII", stream.read(16))
            timestamp = sec * 1_000_000 + usec
            if start is None:
                start = timestamp
            if timestamp >= start + 5_000_000:
                break
            frame = stream.read(size)
            if len(frame) != size:
                raise ValueError("Incomplete packet before end of window")
            offset = 14
            ethertype = frame[12:14]
            while ethertype in (b"\x81\x00", b"\x88\xa8"):
                ethertype = frame[offset + 2:offset + 4]
                offset += 4
            if ethertype != b"\x08\x00" or len(frame) < offset + 20:
                continue
            ip = frame[offset:]
            if ip[9] != 17 or int.from_bytes(ip[6:8], "big") & 0x1fff:
                continue
            udp = 4 * (ip[0] & 15)
            if udp < 20 or len(ip) < udp + 8:
                continue
            port = int.from_bytes(ip[udp + 2:udp + 4], "big")
            if port in (53, 443):
                arrivals[port, ip[16:20]].append(timestamp)

    for port in (53, 443):
        windows = (10, 100, 1000)
        eligible = 0
        filled = dict.fromkeys(windows, 0)
        for (dest_port, _), times in arrivals.items():
            if dest_port != port:
                continue
            times.sort()
            for i, t in enumerate(times):
                if t >= start + 5_000_000 - max(windows):
                    break
                eligible += 1
                if i + 15 < len(times):
                    delay = times[i + 15] - t
                    for window in windows:
                        filled[window] += delay <= window
        for window in windows:
            out.writerow((path.name, port, window, eligible, filled[window],
                          f"{100 * filled[window] / eligible:.3f}"))
