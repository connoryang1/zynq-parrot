"""Time verified UDP echoes to ARM Linux on the reserved board, one request at a time."""
import argparse
import csv
import os
import shlex
import socket
import subprocess
import sys
import time

sizes = (64, 256, 1400)
orders = ((64, 256, 1400), (256, 1400, 64), (1400, 64, 256))
warmup = 8
samples = 128
count = len(orders) * len(sizes) * (warmup + samples)
server = """
import os, socket, sys
client, _, interface, _ = os.environ["SSH_CONNECTION"].split()
with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
    sock.bind((interface, 0))
    sock.settimeout(10)
    print(sock.getsockname()[1], flush=True)
    for _ in range(int(sys.argv[1])):
        data, peer = sock.recvfrom(2048)
        if peer[0] != client or data[:8] != bytes.fromhex(sys.argv[2]):
            raise ValueError("unexpected datagram")
        sock.sendto(data, peer)
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("board", help="user@board-ip on this measurement link")
    args = parser.parse_args()
    nonce = os.urandom(8)
    command = "python3 -u -c " + shlex.quote(server) + f" {count} {nonce.hex()}"
    with subprocess.Popen(["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=8", args.board,
                           command], stdout=subprocess.PIPE, text=True) as remote:
        port = int(remote.stdout.readline())
        writer = csv.writer(sys.stdout, lineterminator="\n")
        writer.writerow(("round", "bytes", "sample", "rtt_ns"))
        sequence = 0
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.connect((args.board.split("@")[-1], port))
            sock.settimeout(3)
            for trial, order in enumerate(orders, 1):
                for size in order:
                    for i in range(-warmup, samples):
                        packet = nonce + sequence.to_bytes(8, "big") + bytes(size - 16)
                        sequence += 1
                        start = time.perf_counter_ns()
                        sock.send(packet)
                        data = sock.recv(2048)
                        elapsed = time.perf_counter_ns() - start
                        if data != packet:
                            raise ValueError("echo mismatch")
                        if i >= 0:
                            writer.writerow((trial, size, i, elapsed))
        if remote.wait(timeout=12):
            raise RuntimeError("board echo process failed")


if __name__ == "__main__":
    main()
