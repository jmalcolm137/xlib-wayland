#!/usr/bin/env python3
"""Generate src/xlib/keysym_table.h from <X11/keysymdef.h>."""

import argparse
import pathlib
import re
import sys


DEF_RE = re.compile(r"^#define\s+XK_([A-Za-z0-9_]+)\s+0x([0-9a-fA-F]+)\b")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("input", nargs="?", default="/usr/include/X11/keysymdef.h",
                    help="Path to keysymdef.h (default: /usr/include/X11/keysymdef.h)")
    ap.add_argument("-o", "--output", default="-",
                    help="Output header path (default: stdout)")
    args = ap.parse_args()

    src = pathlib.Path(args.input).read_text(encoding="utf-8")
    seen = set()
    rows = []
    for line in src.splitlines():
        m = DEF_RE.match(line)
        if not m:
            continue
        name = m.group(1)
        if name in seen:
            continue
        seen.add(name)
        val = int(m.group(2), 16)
        rows.append(f'    {{ "{name}", 0x{val:04x} }},\n')

    out_text = "".join(rows)
    if args.output == "-":
        sys.stdout.write(out_text)
    else:
        pathlib.Path(args.output).write_text(out_text, encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
