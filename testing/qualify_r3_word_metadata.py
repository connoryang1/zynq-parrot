#!/usr/bin/env python3
"""Stage a full-width request length control in a private checked-r3 guest."""
import argparse
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("checkout", type=Path)
parser.add_argument("carrier", type=Path)
args = parser.parse_args()
name = "protected_rpc_hardware_blackparrot.c"
target = args.checkout / "projects/sel4test/apps/sel4test-tests/src/tests" / name
source = args.carrier / "sel4/src" / name
original = source.read_text()
anchor = '    register uint64_t a5 __asm__("a5") = bp_rpc_request_meta((uint8_t)length);'
assert original.count(anchor) == 1
replacement = '''    /* Old r3 reads physical width tags. Materialize an RV64 length. */
    volatile uint64_t full_width_meta = bp_rpc_request_meta((uint8_t)length);
    register uint64_t a5 __asm__("a5") = full_width_meta;'''
text = original.replace(anchor, replacement)
if target.is_symlink():
    assert target.resolve() == source.resolve()
    target.unlink()
    target.write_text(text)
else:
    assert target.read_text() == text
