#!/usr/bin/env python3
"""The views take their colours and measures from the theme: fails on one written out in src/ or examples/.

Allowed: the theme itself, the web page of pxs::controls (CSS of its own), colour data (the colour picker's swatches and gradients) and the
pictures ATC draws.
"""
import pathlib
import re
import sys

REPOSITORY = pathlib.Path(__file__).resolve().parent.parent
ROOT = REPOSITORY / "src"
ALLOWED = ("theme/", "controls/", "widgets/ColorPicker", "atc/")
LITERAL = re.compile(r'#(?:[0-9a-fA-F]{8}|[0-9a-fA-F]{6}|[0-9a-fA-F]{3})\b|QColor\(\s*\d|QColor\(0x|QColor\("|Qt::(?:white|black)\b')
# A measure written out: a radius or a type size in a sheet, a layout gap off the tokens (0 and 1, a hairline, are free)
MEASURE = re.compile(r'border[a-z-]*-radius:\s*\d|font-size:\s*\d|(?:setSpacing|addSpacing|setHorizontalSpacing|setVerticalSpacing)\(\s*(?:[2-9]|\d\d)'
                     r'|setContentsMargins\([^)]*\b(?:[2-9]|\d\d)\b')

found = []
for path in sorted([*ROOT.rglob("*"), *(REPOSITORY / "examples").glob("*.cpp")]):
    name = path.relative_to(ROOT if path.is_relative_to(ROOT) else REPOSITORY).as_posix()
    if path.suffix not in (".h", ".cpp") or name.startswith(ALLOWED):
        continue
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        # "theme: data" marks a colour that is what is shown (a level as grey), not a look
        code = line.split("//")[0]
        if "theme: data" not in line and (LITERAL.search(code) or MEASURE.search(code)):
            found.append(f"{path.relative_to(REPOSITORY).as_posix()}:{number}: {line.strip()}")

if found:
    print("Written out: use a pxs::Palette member, pxs::tokens or a @token.\n" + "\n".join(found))
sys.exit(1 if found else 0)
