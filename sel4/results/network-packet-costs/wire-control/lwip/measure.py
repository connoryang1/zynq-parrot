"""Time complete validated UDP-over-UDP echo transactions through the ARM lwIP control."""
import csv
import ctypes as c
import os
import shlex
import socket
import subprocess
import sys
import time
from relay import load

board, remote_dir, local_lib = sys.argv[1:]
lib = load(local_lib)
nonce = os.urandom(8)
orders = ((64, 512, 1400), (512, 1400, 64), (1400, 64, 512))
samples, warmup = 64, 8
count = (samples + warmup) * sum(map(len, orders))
command = ["python3", "-u", remote_dir + "/relay.py", remote_dir + "/workload.so",
           nonce.hex(), str(count)]
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(("round", "payload_bytes", "sample", "rtt_ns"))
with subprocess.Popen(["ssh", "-o", "BatchMode=yes", board, shlex.join(command)],
                      stdout=subprocess.PIPE, text=True) as remote:
    port = int(remote.stdout.readline())
    sequence = 0
    last_id = None
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
        udp.connect((board.split("@")[-1], port))
        udp.settimeout(5)
        for trial, order in enumerate(orders, 1):
            for size in order:
                for sample in range(-warmup, samples):
                    request = c.create_string_buffer(1428)
                    length = c.c_size_t()
                    sequence += 1
                    if lib.bp_lwip_udp_build_request(request, len(request), size, sequence, c.byref(length)):
                        raise RuntimeError("request construction failed")
                    packet = nonce + request.raw[:length.value]
                    start = time.perf_counter_ns()
                    udp.send(packet)
                    response = udp.recv(2048)
                    elapsed = time.perf_counter_ns() - start
                    reply = response[len(nonce):]
                    ip_id = c.c_uint16()
                    if (not response.startswith(nonce) or
                            lib.bp_lwip_udp_verify_reply(request, length.value, reply,
                                                         len(reply), c.byref(ip_id)) or
                            (last_id is not None and ip_id.value != ((last_id + 1) & 65535))):
                        raise RuntimeError("invalid inner echo or sequence")
                    last_id = ip_id.value
                    if sample >= 0:
                        out.writerow((trial, size, sample, elapsed))
    if remote.wait(timeout=12):
        raise RuntimeError("remote worker failed")
