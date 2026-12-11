import ctypes as c
from pathlib import Path
import socket
import subprocess
import sys
import time
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lwip"))
from relay import load

board, token, folder, so = sys.argv[1:]
lib = load(so)
token = bytes.fromhex(token)
for poll in range(45):
    port = subprocess.run(["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=4", board,
                           "cat " + folder + "/port 2>/dev/null"], stdout=subprocess.PIPE)
    if port.returncode == 0 and port.stdout.strip().isdigit():
        break
    time.sleep(1)
else:
    raise RuntimeError("guest never advertised a UDP port")
last = None
with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
    sock.connect((board.split("@")[-1], int(port.stdout)))
    sock.settimeout(15)
    for slot in range(4):
        request = c.create_string_buffer(1428)
        n = c.c_size_t()
        seq = int.from_bytes(token[:3], "big") + slot
        if lib.bp_lwip_udp_build_request(request, len(request), 64, seq, c.byref(n)):
            raise RuntimeError("could not construct request")
        start = time.monotonic_ns()
        sock.send(token + request.raw[:n.value])
        response = sock.recv(2048)
        elapsed = time.monotonic_ns() - start
        reply = response[len(token):]
        ident = c.c_uint16()
        if not response.startswith(token) or lib.bp_lwip_udp_verify_reply(
                request, n.value, reply, len(reply), c.byref(ident)):
            raise RuntimeError("client rejected reply")
        if last is not None and ident.value != (last + 1) % 65536:
            raise RuntimeError("reply sequence mismatch")
        last = ident.value
        print(slot, ("ipc","protected","protected","ipc")[slot], seq, last, elapsed,
              request.raw[:n.value].hex(), reply.hex(), flush=True)
