#!/usr/bin/env python3
"""Configure a private, pinned log-report carrier for JSON quote measurements."""
import argparse
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--checkout", required=True, type=Path)
parser.add_argument("--build", required=True, type=Path)
parser.add_argument("--carrier", required=True, type=Path)
parser.add_argument("--platform", choices=("blackparrot", "qemu-riscv-virt"), default="blackparrot")
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
apps = root / "software/applications"
checkout = args.checkout.resolve()
if args.platform == "qemu-riscv-virt":
    subprocess.run([args.carrier / "scripts/sel4/materialize_sel4test_ipc_baseline.sh", checkout],
                   check=True)
test = checkout / "projects/sel4test/apps/sel4test-tests"
for dest, source in (("sel4_rpc_adapter_test.c", "os_client.c"), ("sel4_rpc_server.c", "os_server.c")):
    path = test / "src/tests" / dest
    assert path.is_symlink(), f"Expected private materialized carrier symlink: {path}"
    path.unlink()
    path.symlink_to(apps / "log_report" / source)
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
        s += f"target_compile_definitions({name} PRIVATE PRPC_JSON_QUOTE=1 PRPC_BP_TEST=1 PRPC_DATA_SIZE=2048)\n"
    cmake.write_text(s)
# Match the existing carrier's 4 MiB pool for isolated worker creation.
driver = checkout / "projects/sel4test/apps/sel4test-driver/src/main.c"
s = driver.read_text()
assert "allocate_untypeds(untypeds, BIT(" in s
driver.write_text(s.replace("allocate_untypeds(untypeds, BIT(19), 1)",
                            "allocate_untypeds(untypeds, BIT(22), 1)"))
args.build.mkdir(parents=True, exist_ok=True)
command = [str(checkout / "init-build.sh"), "-DPLATFORM=" + args.platform, "-DKernelSel4Arch=riscv64",
    "-DSIMULATION=ON", "-DRELEASE=ON", "-DKernelFastpath=ON", "-DSel4testRpcOnly=ON",
    "-DSel4testRpcPrinting=ON", "-DLibSel4MuslcSysMorecoreBytes=65536",
    "-DLibSel4TestPrinterRegex=^JSONQUOTE",
    "-DCROSS_COMPILER_PREFIX=/home/coyang/zynq-parrot/install/bin/riscv64-unknown-elf-"]
if args.platform == "blackparrot":
    command.append("-DKernelBlackParrotTestFinish=ON")
subprocess.run(command, cwd=args.build, check=True)
