"""Extract the pinned Burmese paragraph from the installed Padauk sample."""
from hashlib import sha256
from html.parser import HTMLParser
from pathlib import Path
import sys


class Paragraphs(HTMLParser):
    def __init__(self):
        super().__init__()
        self.current = None
        self.paragraphs = []

    def handle_starttag(self, tag, attrs):
        if tag == "p":
            self.current = []

    def handle_endtag(self, tag):
        if tag == "p" and self.current is not None:
            self.paragraphs.append("".join(self.current).strip())
            self.current = None

    def handle_data(self, data):
        if self.current is not None:
            self.current.append(data)


source = Path("/usr/share/doc/fonts-sil-padauk/web/Padauk-webfont-example.html")
parser = Paragraphs()
parser.feed(source.read_text(encoding="utf-8"))
sample, = (p for p in parser.paragraphs if "၁၉၄၈" in p)
assert sha256(sample.encode()).hexdigest() == "bbc9d48d02acf1d16c3e58d7babab1cdce96d212797da072594683d7797c1bbd"
Path(sys.argv[1]).write_bytes(sample.encode("utf-16le"))
