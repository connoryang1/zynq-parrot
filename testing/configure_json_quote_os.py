#!/usr/bin/env python3
"""Configure a private, pinned log-report carrier for JSON quote measurements."""
import argparse
import json
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--checkout", required=True, type=Path)
parser.add_argument("--build", required=True, type=Path)
parser.add_argument("--carrier", required=True, type=Path)
parser.add_argument("--platform", choices=("blackparrot", "qemu-riscv-virt"), default="blackparrot")
parser.add_argument("--streams", type=int, choices=(1, 2, 32), default=1)
parser.add_argument("--public-api-r3", action="store_true")
parser.add_argument("--offline-batches", action="store_true",
                    help="time offline batches of 16 and 64 with the same worker build")
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
apps = root / "software/applications"
checkout = args.checkout.resolve()
identity = args.carrier / "source.json"
checkpoint = json.loads(identity.read_text())["carrier_checkpoint"] if identity.exists() else None
checked = checkpoint == "a73d513b64179fe1582b1c084e6beb14bf479e83"
r3 = checked or checkpoint == "adabc478086215c3c22324566159746dc6761f12"
if args.platform == "qemu-riscv-virt":
    subprocess.run([args.carrier / "scripts/sel4/materialize_sel4test_ipc_baseline.sh", checkout],
                   check=True)
if r3 and args.platform == "blackparrot":
    # The production kernel validates the privileged record, then discards its
    # cause. Log that already-authenticated scalar only on the failure path.
    # Preserve the pinned carrier file; specialize this private checkout.
    source = args.carrier / "sel4/platform/blackparrot/kernel/rpc.c"
    target = checkout / "kernel/src/plat/blackparrot/machine/rpc.c"
    original = source.read_text()
    anchor = '            fail("BlackParrot protected RPC fault-record invariant failed");\n        }'
    assert original.count(anchor) == 1
    observed = original.replace(anchor, anchor +
        '\n        printf("JSON_QUOTE_KERNEL_FAULT cause=%lu\\n", (unsigned long)record.cause);')
    observed = observed.replace('#include <api/syscall.h>', '#include <api/syscall.h>\n#include <machine/io.h>')
    if target.is_symlink():
        assert target.resolve() == source.resolve()
        target.unlink()
        target.write_text(observed)
    else:
        assert target.read_text() == observed
test = checkout / "projects/sel4test/apps/sel4test-tests"
for dest, source in (("sel4_rpc_adapter_test.c", "os_client.c"), ("sel4_rpc_server.c", "os_server.c")):
    path = test / "src/tests" / dest
    assert path.is_symlink(), f"Expected private materialized carrier symlink: {path}"
    path.unlink()
    path.symlink_to(apps / "log_report" / source)
if args.public_api_r3:
    if not checked:
        parser.error("--public-api-r3 requires the r3 checked carrier")
    evidence = root / "software/results/json-quote/public-api-r3"
    for dest in ("sel4_rpc_adapter_test.c", "sel4_rpc_server.c"):
        path = test / "src/tests" / dest
        contents = path.read_bytes()
        path.unlink()
        path.write_bytes(contents)
        subprocess.run(["patch", "-p1", "-i", evidence / (dest + ".patch")],
                       cwd=path.parent, check=True)
    for src in ("src/protected_rpc_hardware_blackparrot.c",
                "src/protected_rpc_blackparrot_server.c", "internal/protected_rpc_blackparrot.h"):
        path = test / "src/tests" / Path(src).name
        path.unlink()
        path.write_bytes(subprocess.check_output(
            ["git", "show", "9f95d0d31:sel4/" + src], cwd=root))
cmake = test / "CMakeLists.txt"
s = cmake.read_text()
marker = "# JSON quote benchmark"
if marker not in s:
    anchor = "        src/tests/sel4_rpc_search_service.c\n"
    assert anchor in s
    s = s.replace(anchor, "")
    s += "\n" + marker + "\n"
    for name in ("sel4test-tests", "sel4-rpc-server"):
        sources = [root / "software/runtime/prpc.c", root / "software/runtime/prpc_blackparrot.c",
                   apps / "json_quote/plugin.c"]
        if name == "sel4test-tests":
            sources.append(apps / "json_quote/quote.c")
        s += f"target_sources({name} PRIVATE " + " ".join(f'"{p}"' for p in sources) + ")\n"
        s += f'target_include_directories({name} PRIVATE "{root}/software/include" "{apps}/json_quote")\n'
        s += f"target_compile_definitions({name} PRIVATE PRPC_JSON_QUOTE=1 PRPC_BP_TEST=1 PRPC_DATA_SIZE=2048 QUOTE_STREAMS={args.streams})\n"
        if args.offline_batches:
            s += f"target_compile_definitions({name} PRIVATE PRPC_JSON_OFFLINE_BATCHES=1 QUOTE_BATCH=64)\n"
        if checked:
            s += f"target_compile_definitions({name} PRIVATE PRPC_CHECKED_WORDS=1)\n"
        if r3:
            s += f"target_compile_definitions({name} PRIVATE PRPC_JSON_R3=1)\n"
    cmake.write_text(s)
# Match the existing carrier's 4 MiB pool for isolated worker creation.
driver = checkout / "projects/sel4test/apps/sel4test-driver/src/main.c"
s = driver.read_text()
if not r3:
    assert "allocate_untypeds(untypeds, BIT(" in s
    driver.write_text(s.replace("allocate_untypeds(untypeds, BIT(19), 1)",
                            "allocate_untypeds(untypeds, BIT(22), 1)"))
args.build.mkdir(parents=True, exist_ok=True)
command = [str(checkout / "init-build.sh"), "-DPLATFORM=" + args.platform, "-DKernelSel4Arch=riscv64",
    "-DSIMULATION=ON", "-DRELEASE=ON", "-DKernelFastpath=ON", "-DSel4testRpcOnly=ON",
    "-DSel4testRpcPrinting=ON", "-DLibSel4MuslcSysMorecoreBytes=65536",
    "-DLibSel4TestPrinterRegex=" + ("^JSONQUOTE[0-5]$" if args.offline_batches else "^JSONQUOTE"),
    "-DCROSS_COMPILER_PREFIX=/home/coyang/zynq-parrot/install/bin/riscv64-unknown-elf-"]
if r3:
    command.extend(["-DSel4testRpcSkipThreadResume=ON", "-DSel4testRpcLargePool=ON"])
if args.platform == "blackparrot":
    if r3:
        command.extend(["-DKernelBlackParrotRpcRetarget=ON", "-DKernelBlackParrotRpcBudgetUnits=255",
                        "-DKernelBlackParrotUpLocalFence=ON", "-DKernelBlackParrotAsidReuse=ON"])
    command.append("-DKernelBlackParrotTestFinish=ON")
subprocess.run(command, cwd=args.build, check=True)
(args.build / "quote-profile.json").write_text(json.dumps({
    "streams": args.streams, "public_api_r3": args.public_api_r3, "offline_batches": args.offline_batches}) + "\n")
