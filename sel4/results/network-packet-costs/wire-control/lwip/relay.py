"""Serve encapsulated benchmark IPv4 packets to one client, using the compiled lwIP worker."""
import ctypes as c
import os
import socket
import sys


def load(path):
    lib = c.CDLL(path)
    ptr = c.POINTER(c.c_size_t)
    lib.bp_lwip_udp_process.argtypes = [c.c_void_p, c.c_size_t, c.c_void_p, c.c_size_t, ptr]
    lib.bp_lwip_udp_build_request.argtypes = [c.c_void_p, c.c_size_t, c.c_size_t, c.c_uint32, ptr]
    lib.bp_lwip_udp_verify_reply.argtypes = [c.c_void_p, c.c_size_t, c.c_void_p, c.c_size_t,
                                            c.POINTER(c.c_uint16)]
    return lib


if __name__ == "__main__":
    lib = load(sys.argv[1])
    nonce = bytes.fromhex(sys.argv[2])
    client, _, interface, _ = os.environ["SSH_CONNECTION"].split()
    if lib.bp_lwip_udp_init() != 0:
        raise RuntimeError("lwIP initialization failed")
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
        udp.bind((interface, 0))
        udp.settimeout(12)
        print(udp.getsockname()[1], flush=True)
        for _ in range(int(sys.argv[3])):
            packet, peer = udp.recvfrom(2048)
            if peer[0] != client or not packet.startswith(nonce):
                raise ValueError("unexpected sender or run identifier")
            inner = packet[len(nonce):]
            reply = c.create_string_buffer(1428)
            length = c.c_size_t()
            if lib.bp_lwip_udp_process(inner, len(inner), reply, len(reply), c.byref(length)):
                raise RuntimeError("lwIP rejected request")
            udp.sendto(nonce + reply.raw[:length.value], peer)
    lib.bp_lwip_udp_close()
