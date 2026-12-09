#!/usr/bin/env python3
"""Generate src/xlib/rgb_table.h from data/rgb.txt."""

import argparse
import pathlib
import re
import sys


LINE_RE = re.compile(r"^\s*(\d+)\s+(\d+)\s+(\d+)\s+(.+?)\s*$")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("input", nargs="?", default="data/rgb.txt",
                    help="Path to rgb.txt (default: data/rgb.txt)")
    ap.add_argument("-o", "--output", default="-",
                    help="Output header path (default: stdout)")
    args = ap.parse_args()

    src = pathlib.Path(args.input).read_text(encoding="utf-8")
    rows = []
    for raw in src.splitlines():
        s = raw.strip()
        if not s or s.startswith("!") or s.startswith("#"):
            continue
        m = LINE_RE.match(raw)
        if not m:
            continue
        r, g, b, name = int(m.group(1)), int(m.group(2)), int(m.group(3)), m.group(4)
        esc = name.replace("\\", "\\\\").replace('"', '\\"')
        rows.append(f'    {{ "{esc}", {r}, {g}, {b} }},\n')

    out_text = "".join(rows)
    if args.output == "-":
        sys.stdout.write(out_text)
    else:
        pathlib.Path(args.output).write_text(out_text, encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
