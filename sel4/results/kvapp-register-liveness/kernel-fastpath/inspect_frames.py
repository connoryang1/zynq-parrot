"""Verify and count the linked RV64 fastpath frame instructions in the FPGA guest."""
import argparse
import hashlib
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("kernel", type=Path)
parser.add_argument("nbf", type=Path)
parser.add_argument("--objdump", default="riscv64-unknown-elf-objdump")
parser.add_argument("--timed", action="store_true", help="check the register-timing guest and its counter windows")
args = parser.parse_args()
digest = hashlib.sha256(args.nbf.read_bytes()).hexdigest()
expected_digest = ("cb6faf963f3e6464f318d86cbcdaf31f0e2caef8395ca212056d0a47ba8a012d" if args.timed
                   else "467fae32617873d76dddd4c4f1a167a2b36cc613a5b22186968fe2f931d5dd24")
if digest != expected_digest:
    raise ValueError("unexpected guest image")
base = 0x80000000
image = bytearray()
for line in args.nbf.read_text().splitlines():
    op, address, data = (int(x, 16) for x in line.split("_"))
    if op == 3 and address >= base:
        offset = address - base
        end = offset + 8
        if end > len(image):
            image.extend(bytes(end - len(image)))
        image[offset:end] = data.to_bytes(8, "little")

print("Guest NBF SHA-256", digest)
for symbol in ("trap_entry", "c_handle_fastpath_call", "c_handle_fastpath_reply_recv"):
    listing = subprocess.check_output([args.objdump, "-d", "--disassemble=" + symbol,
                                       args.kernel], text=True)
    instructions = re.findall(r"^([0-9a-f]+):\s+([0-9a-f]+)\s+(\S+)([^\n]*)", listing, re.M)
    if symbol == "trap_entry":
        # Include the common entry before the interrupt/exception/syscall branch.
        stop = next(i for i, row in enumerate(instructions) if row[2] == "bltz")
        block = instructions[:stop]
        opcode = "sd"
        expected = set(range(0, 248, 8))
    else:
        start = next(i for i, row in enumerate(instructions)
                     if row[2] == "ld" and row[3].strip() == "ra,0(t0)")
        stop = next(i for i in range(start, len(instructions)) if instructions[i][2] == "sret")
        block = instructions[start:stop + 1]
        opcode = "ld"
        expected = set(range(0, 248, 8)) - {72, 80}  # a0 and a1 provided directly
    code = b"".join(bytes.fromhex(row[1])[::-1] for row in instructions)
    function_offset = image.find(code)
    if function_offset < 0 or image.find(code, function_offset + 1) >= 0:
        raise ValueError(f"could not locate the complete {symbol} uniquely in the staged image")
    location = function_offset + int(block[0][0], 16) - int(instructions[0][0], 16)
    offsets = []
    for _, _, op, operands in block:
        frame = re.fullmatch(r"\w+,(\d+)\(t0\)", operands.strip())
        if op == opcode and frame and int(frame[1]) < 248:
            offsets.append(int(frame[1]))
    if len(offsets) != len(expected) or set(offsets) != expected:
        raise ValueError(f"{symbol} register slots differ: {offsets}")
    print(f"{symbol}: {len(offsets)} GPR frame {opcode}, {len(offsets)*8} bytes; "
          f"instruction block {block[0][0]}..{block[-1][0]} found at image address {base+location:#x}")
    if args.timed:
        bounds = [i for i, row in enumerate(instructions)
                  if row[2] == "csrr" and row[3].strip().endswith(",0xcc0")]
        if len(bounds) != 2:
            raise ValueError(f"{symbol}: expected two timer reads")
        window = instructions[bounds[0]+1:bounds[1]]
        slots = [row[3].strip() for row in window]
        expected_count = 29 if opcode == "sd" else 25
        if (len(window) != expected_count or len(set(slots)) != expected_count
                or any(row[2] != opcode or not re.fullmatch(r"\w+,\d+\(t0\)", row[3].strip())
                       for row in window)):
            raise ValueError(f"{symbol}: unexpected timer window")
        print(f"  Timed window: {len(window)} consecutive {opcode} instructions, "
              f"{window[0][0]}..{window[-1][0]}")
