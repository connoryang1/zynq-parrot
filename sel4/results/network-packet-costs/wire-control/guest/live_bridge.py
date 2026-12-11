"""Forward four IPv4 packets between UDP and the seL4 benchmark console."""
import os
import pty
import re
import socket
import subprocess
import sys

token, address, allowed, port_file = sys.argv[1:5]
token = bytes.fromhex(token)
master, slave = pty.openpty()
with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
    udp.bind((address, 0))
    udp.settimeout(15)
    proc = subprocess.Popen(sys.argv[5:], stdin=subprocess.PIPE, stdout=slave, stderr=slave)
    os.close(slave)
    pending = None
    slots = 0
    try:
        with os.fdopen(master, 'rb') as serial:
            while True:
                try:
                    line = serial.readline()
                except OSError as err:
                    if err.errno != 5:
                        raise
                    break
                if not line:
                    break
                sys.stdout.buffer.write(line)
                sys.stdout.buffer.flush()
                line = line.strip()
                if line == ('WIRE_READY %d 0' % slots).encode():
                    if pending is not None or slots >= 4:
                        raise ValueError('unexpected guest request')
                    if slots == 0:
                        with open(port_file + '.tmp', 'w') as f:
                            print(udp.getsockname()[1], file=f)
                        os.rename(port_file + '.tmp', port_file)
                    packet, pending = udp.recvfrom(2048)
                    if pending[0] != allowed or not packet.startswith(token) or len(packet) != len(token) + 92:
                        raise ValueError('unexpected datagram')
                    proc.stdin.write(packet[len(token):].hex().encode() + b'\n')
                    proc.stdin.flush()
                elif line.startswith(b'WIRE_REPLY '):
                    match = re.fullmatch(b'WIRE_REPLY ([0-3]) 0 ([a-f0-9]{184})', line)
                    if not match or int(match[1]) != slots or pending is None:
                        raise ValueError('unexpected guest reply')
                    udp.sendto(token + bytes.fromhex(match[2].decode()), pending)
                    pending = None
                    slots += 1
    finally:
        proc.stdin.close()
    if proc.wait() or slots != 4:
        raise RuntimeError('incomplete FPGA guest run')
