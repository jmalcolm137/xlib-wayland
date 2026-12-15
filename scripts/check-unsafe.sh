#!/usr/bin/env bash
# check-unsafe.sh — ratchet the Safe C escape hatches.
#
#   Compare the number of __unsafe occurrences per source file against the
#   committed baseline.  The migration may reduce counts, but new escapes in
#   existing files or new files must not be added.  Regenerate the baseline
#   explicitly when a change removes escapes:
#
#     MW_UPDATE_UNSAFE_BASELINE=1 scripts/check-unsafe.sh
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
baseline="$ROOT/scripts/unsafe-baseline.txt"
current="$(mktemp)"
trap 'rm -f "$current"' EXIT

# Count only the bare __unsafe annotation/block token, not helpers such as
# __unsafe_indexable or __unsafe_forge_single.
while IFS= read -r file; do
    count="$(grep -oE '\b__unsafe\b' "$file" 2>/dev/null | wc -l || true)"
    if [ "$count" -gt 0 ]; then
        printf '%4d %s\n' "$count" "${file#"$ROOT/"}"
    fi
done < <(find "$ROOT/src" "$ROOT/tools" "$ROOT/tests" -type f \
             \( -name '*.c' -o -name '*.h' \) | LC_ALL=C sort) \
    | LC_ALL=C sort -k2 > "$current"

if [ -n "${MW_UPDATE_UNSAFE_BASELINE:-}" ]; then
    cp "$current" "$baseline"
    total="$(awk '{sum += $1} END {print sum + 0}' "$baseline")"
    echo "updated scripts/unsafe-baseline.txt ($total __unsafe occurrences)"
    exit 0
fi

if [ ! -f "$baseline" ]; then
    echo "missing scripts/unsafe-baseline.txt; run with MW_UPDATE_UNSAFE_BASELINE=1" >&2
    exit 1
fi

if diff -u "$baseline" "$current"; then
    total="$(awk '{sum += $1} END {print sum + 0}' "$current")"
    echo "Safe C escape hatches match baseline ($total __unsafe occurrences)"
    exit 0
fi

echo "Safe C escape hatch counts changed; new __unsafe code is not allowed." >&2
echo "If this change only removes escapes, update with:" >&2
echo "  MW_UPDATE_UNSAFE_BASELINE=1 scripts/check-unsafe.sh" >&2
exit 1
