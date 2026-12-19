#!/usr/bin/env bash
# check-unsafe.sh — ratchet the Safe C escape hatches.
#
# Check two per-file baselines:
#   scripts/unsafe-baseline.txt        bare __unsafe annotation/block tokens
#   scripts/unsafe-macro-baseline.txt  uses of macros that expand to __unsafe
#                                      or the __unsafe_forge_* builtins
#
# The macro list is derived from the tree: every macro whose replacement
# contains __unsafe / __unsafe_forge_* directly or through another such macro
# (for example MW_AT, RES_AT, RENDER_FORGE, HC_WL_EXPR or wl_list_for_each)
# counts at every use.  New macros that simply hide an unsafe invocation are
# therefore caught too.  Regenerate a baseline only when a change removes
# escapes:
#
#   MW_UPDATE_UNSAFE_BASELINE=1 scripts/check-unsafe.sh
#   MW_UPDATE_UNSAFE_MACRO_BASELINE=1 scripts/check-unsafe.sh
#
# The macro baseline never accepts an increase; adding a use requires porting
# the code or replacing it with checked operations instead.
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
unsafe_baseline="$ROOT/scripts/unsafe-baseline.txt"
macro_baseline="$ROOT/scripts/unsafe-macro-baseline.txt"
current="$(mktemp)"
current_macros="$(mktemp)"
trap 'rm -f "$current" "$current_macros"' EXIT

sources() {
    find "$ROOT/src" "$ROOT/tools" "$ROOT/tests" -type f \
        \( -name '*.c' -o -name '*.h' \) | LC_ALL=C sort
}

while IFS= read -r file; do
    count="$(grep -oE '\b__unsafe\b' "$file" 2>/dev/null | wc -l || true)"
    if [ "$count" -gt 0 ]; then
        printf '%4d %s\n' "$count" "${file#"$ROOT/"}"
    fi
done < <(sources) | LC_ALL=C sort -k2 > "$current"

# Discover every macro that expands to __unsafe or an __unsafe_forge_* builtin,
# directly or transitively, then count its uses in scanned sources.
python3 - "$ROOT" "$current_macros" <<'PY'
import pathlib
import re
import sys

root = pathlib.Path(sys.argv[1])
output = pathlib.Path(sys.argv[2])
scan_dirs = [root / name for name in ("src", "tools", "tests")]
definition_dirs = scan_dirs + [root / "vendor"]

define_re = re.compile(r"^\s*#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)")
identifier_re = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
escape_markers = {
    "__unsafe",
    "__unsafe_forge_single",
    "__unsafe_forge_null_terminated",
}


def source_files(dirs):
    files = []
    for base in dirs:
        if base.is_dir():
            files.extend(
                path
                for path in base.rglob("*")
                if path.is_file() and path.suffix in (".c", ".h")
            )
    return sorted(files, key=lambda path: path.relative_to(root).as_posix())


def logical_lines(text):
    lines = text.splitlines()
    index = 0
    while index < len(lines):
        line = lines[index]
        while line.endswith("\\") and index + 1 < len(lines):
            index += 1
            line = line[:-1] + " " + lines[index]
        yield line
        index += 1


def macro_body(line, name_end):
    rest = line[name_end:]
    if not rest.startswith("("):
        return rest
    depth = 0
    for index, char in enumerate(rest):
        if char == "(":
            depth += 1
        elif char == ")":
            depth -= 1
            if depth == 0:
                return rest[index + 1 :]
    return ""


macro_bodies = {}
for path in source_files(definition_dirs):
    try:
        text = path.read_text(errors="replace")
    except OSError:
        continue
    for line in logical_lines(text):
        match = define_re.match(line)
        if not match:
            continue
        name = match.group(1)
        body = macro_body(line, match.end())
        macro_bodies.setdefault(name, set()).update(identifier_re.findall(body))

unsafe_macros = {
    name
    for name, body in macro_bodies.items()
    if name not in escape_markers and body & escape_markers
}
changed = True
while changed:
    changed = False
    for name, body in macro_bodies.items():
        if name in escape_markers or name in unsafe_macros:
            continue
        if body & unsafe_macros:
            unsafe_macros.add(name)
            changed = True

rows = []
for path in source_files(scan_dirs):
    try:
        text = path.read_text(errors="replace")
    except OSError:
        continue
    count = sum(
        1 for token in identifier_re.findall(text) if token in unsafe_macros
    )
    if count:
        rows.append((path.relative_to(root).as_posix(), count))

rows.sort(key=lambda row: row[0])
output.write_text(
    "".join(f"{count:4d} {name}\n" for name, count in rows),
    encoding="utf-8",
)
PY

updated=0
if [ -n "${MW_UPDATE_UNSAFE_BASELINE:-}" ]; then
    cp "$current" "$unsafe_baseline"
    total="$(awk '{sum += $1} END {print sum + 0}' "$unsafe_baseline")"
    echo "updated scripts/unsafe-baseline.txt ($total __unsafe occurrences)"
    updated=1
fi
if [ -n "${MW_UPDATE_UNSAFE_MACRO_BASELINE:-}" ]; then
    if [ -f "$macro_baseline" ] && ! awk '
        NR == FNR { old[$2] = $1; next }
        $1 + 0 > old[$2] + 0 {
            printf "macro use increase in %s: %d -> %d\n", $2, old[$2] + 0, $1
            bad = 1
        }
        END { exit bad ? 1 : 0 }
    ' "$macro_baseline" "$current_macros"; then
        echo "refusing to increase scripts/unsafe-macro-baseline.txt" >&2
        exit 1
    fi
    cp "$current_macros" "$macro_baseline"
    total="$(awk '{sum += $1} END {print sum + 0}' "$macro_baseline")"
    echo "updated scripts/unsafe-macro-baseline.txt ($total unsafe-macro uses)"
    updated=1
fi
if [ "$updated" -eq 1 ]; then
    exit 0
fi

status=0
if [ ! -f "$unsafe_baseline" ]; then
    echo "missing scripts/unsafe-baseline.txt; run with MW_UPDATE_UNSAFE_BASELINE=1" >&2
    status=1
elif diff -u "$unsafe_baseline" "$current"; then
    total="$(awk '{sum += $1} END {print sum + 0}' "$current")"
    echo "Safe C escape hatches match baseline ($total __unsafe occurrences)"
else
    echo "Safe C escape hatch counts changed; new __unsafe code is not allowed." >&2
    status=1
fi

if [ ! -f "$macro_baseline" ]; then
    echo "missing scripts/unsafe-macro-baseline.txt; run with MW_UPDATE_UNSAFE_MACRO_BASELINE=1" >&2
    status=1
elif diff -u "$macro_baseline" "$current_macros"; then
    total="$(awk '{sum += $1} END {print sum + 0}' "$current_macros")"
    echo "Unsafe-macro uses match baseline ($total uses)"
else
    echo "Unsafe-macro uses changed; new uses of macros hiding __unsafe are not allowed." >&2
    status=1
fi

if [ "$status" -ne 0 ]; then
    echo "If a change only removes escapes or macro uses, regenerate with:" >&2
    echo "  MW_UPDATE_UNSAFE_BASELINE=1 scripts/check-unsafe.sh" >&2
    echo "  MW_UPDATE_UNSAFE_MACRO_BASELINE=1 scripts/check-unsafe.sh" >&2
fi
exit "$status"
