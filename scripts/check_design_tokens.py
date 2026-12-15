#!/usr/bin/env python3
"""The views take their colours from the theme: fails on a colour written out in src/.

Allowed: the theme itself, the web page of pxs::controls (CSS of its own), colour data (the colour picker's swatches and gradients) and the
pictures ATC draws.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent / "src"
ALLOWED = ("theme/", "controls/", "widgets/ColorPicker", "atc/")
LITERAL = re.compile(r'#(?:[0-9a-fA-F]{6}|[0-9a-fA-F]{3})\b|QColor\(\s*\d|QColor\(0x')

found = []
for path in sorted(ROOT.rglob("*")):
    name = path.relative_to(ROOT).as_posix()
    if path.suffix not in (".h", ".cpp") or name.startswith(ALLOWED):
        continue
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if LITERAL.search(line.split("//")[0]):
            found.append(f"src/{name}:{number}: {line.strip()}")

if found:
    print("Colours written out: use a pxs::Palette member or a @token.\n" + "\n".join(found))
sys.exit(1 if found else 0)
