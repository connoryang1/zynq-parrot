"""Check where the native benchmark maps the zlib adapter. Requires Linux strace."""
import argparse
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("build", type=Path, help="absolute or relative Makefile.application build directory")
build = parser.parse_args().build.resolve()
caller, worker, plugin = (build / name for name in ("log-report", "prpc-worker", "zlib-plugin.so"))
for mode, expected in (("direct", {caller: [True], worker: []}),
                       ("process", {caller: [False], worker: [True] * 3})):
    with TemporaryDirectory() as tmp:
        prefix = Path(tmp) / "loads"
        run = subprocess.run(["strace", "-ff", "-yy", "-s", "4096", "-e", "trace=execve,mmap",
                              "-o", str(prefix), caller, worker, plugin, "1", mode, "narrow"],
                             text=True, stdout=subprocess.PIPE, check=True)
        if "PASS matched access-log reports" not in run.stdout:
            raise ValueError("Report validation did not finish")
        observed = {caller: [], worker: []}
        for trace in prefix.parent.glob("loads.*"):
            lines = trace.read_text().splitlines()
            for exe in observed:
                if any(line.startswith(f'execve("{exe}",') and line.endswith("= 0") for line in lines):
                    observed[exe].append(any(line.startswith("mmap(") and "PROT_EXEC" in line
                                             and f"<{plugin}>" in line and " = -1" not in line
                                             for line in lines))
        if observed != expected:
            raise ValueError(f"Unexpected executable plugin mappings for {mode}: {observed}")
        print(f"{mode}: caller mapping={observed[caller][0]}, worker mappings={sum(observed[worker])}")
