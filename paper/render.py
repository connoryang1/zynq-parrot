"""Render the shareable draft from a committed manuscript. Requires Markdown 3.7 and WeasyPrint 52.5."""
import subprocess
from pathlib import Path
from urllib.parse import quote, urlsplit
from xml.etree import ElementTree as ET

import markdown
from weasyprint import HTML

paper = Path(__file__).resolve().parent
root = paper.parent
source = paper / "protected-rpc.md"
revision = subprocess.check_output(
    ["git", "log", "-1", "--format=%H", "--", source.name, "figures"], cwd=paper, text=True
).strip()
document = ET.fromstring("<main>" + markdown.markdown(source.read_text(), extensions=["tables"]) + "</main>")
for link in document.iter("a"):
    url = urlsplit(link.attrib["href"])
    if url.scheme or not url.path:
        continue
    target = (paper / url.path).resolve().relative_to(root).as_posix()
    subprocess.run(["git", "cat-file", "-e", f"{revision}:{target}"], check=True, cwd=root)
    link.set("href", f"https://github.com/connoryang1/zynq-parrot/blob/{revision}/{quote(target)}"
             + (f"#{url.fragment}" if url.fragment else ""))

# Keep artwork and table captions with their associated content across page breaks.
blocks = list(document)
for i, block in enumerate(blocks[:-1]):
    following = blocks[i + 1]
    if block.find("img") is not None or (block.tag == "table" and
            "".join(following.itertext()).startswith("Table ")):
        group = ET.Element("figure")
        document.insert(list(document).index(block), group)
        for child in (block, following):
            document.remove(child)
            group.append(child)
        following.set("class", "caption")

style = """
@page { size: letter; margin: .70in .80in .69in;
  @bottom-right { content: counter(page); font: 9pt 'DejaVu Sans'; color: #536675; } }
body { font: 11pt/1.35 'Liberation Serif', serif; color: #18252e; }
h1, h2, h3, th { font-family: 'DejaVu Sans', sans-serif; }
h1 { font-size: 25pt; line-height: 1.08; margin: 0 0 16pt; }
h2 { font-size: 15pt; line-height: 1.17; margin: 15pt 0 5pt; color: #203e4b; }
h3 { font-size: 11.5pt; margin: 13pt 0 4pt; }
p { margin: 0 0 7pt; orphans: 3; widows: 3; }
a { color: #115b70; text-decoration: underline; }
code { font: 9pt 'DejaVu Sans Mono', monospace; }
figure { margin: 8pt 0; page-break-inside: avoid; }
figure img { display: block; width: 100%; }
.caption, td, th { font-size: 9.8pt; line-height: 1.28; }
table { page-break-inside: avoid; width: 100%; border-collapse: collapse; margin: 6pt 0; }
tr { page-break-inside: avoid; }
td, th { padding: 4pt 5pt; vertical-align: top; border-bottom: .5pt solid #bdcbd0; }
th { text-align: left; color: #203e4b; background: #eaf0f2; }
"""
title = document.findtext("h1")
body = ET.tostring(document, encoding="unicode", method="html")
HTML(string=f'<html lang="en"><title>{title}</title><style>{style}</style>{body}</html>',
     base_url=str(paper) + "/").write_pdf(paper / "protected-rpc.pdf")
