"""Time Firefox paragraph layout using SIL's installed Padauk sample and font."""
import argparse
from hashlib import sha256
from html.parser import HTMLParser
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
import os
from pathlib import Path
import signal
import subprocess
import tempfile
import time

class Paragraphs(HTMLParser):
    def __init__(self):
        super().__init__()
        self.inside = False
        self.paragraphs = []
    def handle_starttag(self, tag, attrs):
        if tag == "p":
            self.inside = True
            self.paragraphs.append("")
    def handle_endtag(self, tag):
        if tag == "p":
            self.inside = False
    def handle_data(self, text):
        if self.inside:
            self.paragraphs[-1] += text

def run(binary, sample, mode):
    page = Path(__file__).with_name("layout.html").read_bytes()
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass
        def do_GET(self):
            data = {"/": page, "/sample": sample}.get(self.path)
            if data is None:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Type", ("text/html" if self.path == "/" else "text/plain") + "; charset=utf-8")
            self.send_header("Cross-Origin-Opener-Policy", "same-origin")
            self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
            self.end_headers()
            self.wfile.write(data)
        def do_POST(self):
            if self.path != "/result":
                self.send_error(404)
                return
            self.server.result = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
            self.send_response(204)
            self.end_headers()
    with HTTPServer(("127.0.0.1", 0), Handler) as server, tempfile.TemporaryDirectory() as profile:
        prefs = {"browser.shell.checkDefaultBrowser": False, "browser.aboutwelcome.enabled": False,
                 "browser.startup.firstrunSkipsHomepage": True}
        if mode == "disabled":
            prefs["gfx.font_rendering.graphite.enabled"] = False
        Path(profile, "user.js").write_text("".join(
            f"user_pref({json.dumps(k)}, {json.dumps(v)});\n" for k,v in prefs.items()))
        server.timeout = 0.5
        server.result = None
        proc = subprocess.Popen([binary, "--headless", "--no-remote", "--profile", profile,
            f"http://127.0.0.1:{server.server_port}/"], start_new_session=True,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            deadline = time.monotonic() + 60
            while server.result is None and proc.poll() is None and time.monotonic() < deadline:
                server.handle_request()
            if not server.result or "error" in server.result:
                raise RuntimeError(f"{mode}: {server.result}, browser status {proc.poll()}")
            return server.result
        finally:
            if proc.poll() is None:
                os.killpg(proc.pid, signal.SIGTERM)
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                os.killpg(proc.pid, signal.SIGKILL)
                proc.wait()

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firefox", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--pairs", type=int, default=6)
    args = parser.parse_args()
    source = Path("/usr/share/doc/fonts-sil-padauk/web/Padauk-webfont-example.html")
    paragraphs = Paragraphs()
    paragraphs.feed(source.read_text())
    sample, = [p.strip() for p in paragraphs.paragraphs if "၁၉၄၈" in p]
    sample = sample.encode()
    result = {"firefox": subprocess.check_output([args.firefox,"--version"], text=True).strip(),
              "font_sha256": sha256(Path("/usr/share/fonts/truetype/padauk/Padauk-Regular.ttf").read_bytes()).hexdigest(),
              "sample_sha256": sha256(sample).hexdigest(), "runs": []}
    for pair in range(args.pairs):
        for mode in (("default","disabled") if pair % 2 == 0 else ("disabled","default")):
            result["runs"].append(dict(mode=mode, pair=pair, **run(args.firefox, sample, mode)))
            args.output.write_text(json.dumps(result) + "\n")
