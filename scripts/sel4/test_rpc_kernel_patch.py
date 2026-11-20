#!/usr/bin/env python3
"""Apply the integration patch to pinned upstream files and check hook coverage."""

import hashlib
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile


def function(text, name):
    """Return a whole C function, including nested braces, from known source."""
    match = re.search(r"(?:static inline void|void[^\n]*|exception_t) "
                      + re.escape(name) + r"\([^;]*?\)\s*\{", text)
    if not match:
        raise AssertionError(f"missing function: {name}")
    start = match.start()
    depth = 1
    position = match.end()
    while depth:
        char = text[position]
        depth += (char == "{") - (char == "}")
        position += 1
    return text[start:position]


def run(*args, **kwargs):
    return subprocess.run(args, check=True, **kwargs)


def main():
    source = Path(sys.argv[1]).resolve()
    project = Path(__file__).resolve().parents[2]
    patch = project / "sel4/patches/sel4-blackparrot-rpc-kernel.patch"
    contents = patch.read_text()
    entries = re.findall(r"diff --git a/(\S+) b/\S+\nindex (\w+)\.\.(\w+)",
                         contents)
    assert entries
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        for relative, _, _ in entries:
            target = work / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes((source / relative).read_bytes())
        # Accept a pristine checkout or an already materialized candidate.
        check = subprocess.run(["git", "apply", "--check", str(patch)],
                               cwd=work, capture_output=True)
        if check.returncode:
            run("git", "apply", "--reverse", "--check", str(patch), cwd=work)
            run("git", "apply", "--reverse", str(patch), cwd=work)
        originals = {}
        for relative, before, _ in entries:
            data = (work / relative).read_bytes()
            blob = hashlib.sha1(f"blob {len(data)}\0".encode() + data).hexdigest()
            assert blob.startswith(before), f"not pinned upstream: {relative}"
            originals[relative] = data
        run("git", "apply", "--check", str(patch), cwd=work)
        run("git", "apply", str(patch), cwd=work)

        arch = function((work / "include/arch/riscv/arch/kernel/traps.h")
                        .read_text(), "arch_c_exit_hook")
        common = function((source / "include/kernel/traps.h").read_text(),
                          "c_exit_hook")
        assert "bp_rpc_kernel_exit();" in arch
        assert "arch_c_exit_hook();" in common
        for relative, name in [
            ("src/arch/riscv/c_traps.c", "restore_user_context"),
            ("include/arch/riscv/arch/fastpath/fastpath.h", "fastpath_restore"),
        ]:
            body = function((source / relative).read_text(), name)
            assert body.index("c_exit_hook();") < body.index("NODE_UNLOCK_IF_HELD")
            assert body.index("c_exit_hook();") < body.index('"sret"')
        control = function((work / "src/object/tcb.c").read_text(),
                           "decodeTCBInvocation")
        assert control.index("bp_rpc_finalise_tcb(") < control.index("switch (invLabel)")
        finalise = (work / "src/object/objecttype.c").read_text()
        endpoint = finalise.split("case cap_endpoint_cap:", 1)[1]
        assert endpoint.index("bp_rpc_finalise_endpoint(") < endpoint.index("if (final)")
        cnode = (work / "src/object/cnode.c").read_text()
        for name, hook, mutation in [
            ("cteMove", "bp_rpc_cap_change(srcSlot->cap)", "destSlot->cap = newCap"),
            ("cteSwap", "bp_rpc_cap_change(slot1->cap)", "slot1->cap = cap2"),
            ("cteSwap", "bp_rpc_cap_change(slot2->cap)", "slot1->cap = cap2"),
            ("cteRevoke", "bp_rpc_cap_change(slot->cap)", "for (nextPtr"),
        ]:
            body = function(cnode, name)
            assert body.index(hook) < body.index(mutation)

        # Execute the actual common->arch hook chain with the real adapter and
        # a same-VSpace sibling; the surrounding register restoration is asm.
        harness = work / "hook-test.c"
        harness.write_text(
            '#define main adapter_test_main\n'
            '#include "protected_rpc_kernel_test.c"\n'
            '#undef main\n#define CONFIG_PLAT_BLACKPARROT\n'
            + arch + "\n" + common + "\n"
            'int main(void) { fixture(); bind_ok(); c_exit_hook();\n'
            'assert(revokes == 0); ksCurThread = &sibling; c_exit_hook();\n'
            'expect_revoked(); return 0; }\n')
        run(*shlex.split(os.environ.get("CC", "cc")), "-std=gnu11", "-Wall",
            "-Wextra", "-Werror", f"-I{project}/sel4/tests",
            f"-I{project}/sel4/internal", str(harness), "-o", str(work / "hook-test"))
        run(str(work / "hook-test"))
        run("git", "apply", "--reverse", str(patch), cwd=work)
        for relative, original in originals.items():
            assert (work / relative).read_bytes() == original
    print("pinned kernel patch, slow/fastpath return coverage, and hook execution: PASS")


if __name__ == "__main__":
    main()
