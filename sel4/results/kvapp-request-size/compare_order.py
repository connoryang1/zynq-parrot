"""Validate a complete ABBA multi-get board boot before comparing its four passes."""
import re
import sys
from pathlib import Path

from summarize import read_boot

ORDER = ("chunk4-ipc-a", "ordered-checked-a", "ordered-checked-b", "chunk4-ipc-b")


def compare(path):
    data = read_boot(path, additional_paths=(*ORDER, "batched-ipc-b"))
    text = path.read_text().split("RUNNER_EXIT=", 1)[0]
    paths = re.findall(r"^SEL4_RPC_KVAPP path=(\S+)", text, re.M)
    start = paths.index(ORDER[0])
    if tuple(paths[start:start + 4]) != ORDER:
        raise ValueError("expected four adjacent IPC/RPC/RPC/IPC measurements")
    if ("Test suite passed." not in text or "FAILURES DETECTED" in text
            or "Test suite failed." in text or "checksum=0xc847fc939ad9c437 match=1" not in text):
        raise ValueError("missing successful guest suite or independent stream checksum")
    ipc_a, rpc_a, rpc_b, ipc_b = (sum(data[p].values()) for p in ORDER)
    return ipc_a, rpc_a, rpc_b, ipc_b


if __name__ == "__main__":
    for name in sys.argv[1:]:
        ipc_a, rpc_a, rpc_b, ipc_b = compare(Path(name))
        print(f"{Path(name).name}: IPC/RPC/RPC/IPC cycles {ipc_a}/{rpc_a}/{rpc_b}/{ipc_b}; "
              f"pairs {ipc_a/rpc_a:.5f}x and {ipc_b/rpc_b:.5f}x; "
              f"pooled {(ipc_a+ipc_b)/(rpc_a+rpc_b):.5f}x")
