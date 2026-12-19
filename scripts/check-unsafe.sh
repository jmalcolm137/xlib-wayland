#!/usr/bin/env bash
# check-unsafe.sh — ratchet the Safe C escape hatches.
#
# Check two per-file baselines:
#   scripts/unsafe-baseline.txt        bare __unsafe annotation/block tokens
#   scripts/unsafe-macro-baseline.txt  uses of the audited escape macros
#
# The migration may reduce counts, but new escapes or new uses of the shared
# escape macros are not allowed.  Regenerate a baseline explicitly when a
# change only removes escapes:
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

# Macros that expand into the shared __unsafe block or forge raw pointers.
# Keep this list in sync with the escape wrappers in mw_safe.h and hc.h.
macro_re='\b(MW_UNSAFE_EXPR_IMPL|MW_UNSAFE_EXPR|MW_UNSAFE_VOID|MW_AT|MW_FORGE_PTR|MW_WL_CONTAINER_OF|MW_WL_LIST_FOR_EACH_SAFE|MW_WL_LIST_FOR_EACH|MW_WL_ARRAY_PTR|MW_WL_ARRAY_FOR_EACH|MW_ADD_LISTENER|mw_memcpy|HC_WL_EXPR|HC_WL_VOID|HC_DATA|HC_FORGE_PTR|HC_AT)\b'

while IFS= read -r file; do
    count="$(grep -oE '\b__unsafe\b' "$file" 2>/dev/null | wc -l || true)"
    if [ "$count" -gt 0 ]; then
        printf '%4d %s\n' "$count" "${file#"$ROOT/"}"
    fi
done < <(sources) | LC_ALL=C sort -k2 > "$current"

while IFS= read -r file; do
    count="$(grep -oE "$macro_re" "$file" 2>/dev/null | wc -l || true)"
    if [ "$count" -gt 0 ]; then
        printf '%4d %s\n' "$count" "${file#"$ROOT/"}"
    fi
done < <(sources) | LC_ALL=C sort -k2 > "$current_macros"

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
    echo "updated scripts/unsafe-macro-baseline.txt ($total audited macro uses)"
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
    echo "Audited escape-macro uses match baseline ($total uses)"
else
    echo "Audited escape-macro uses changed; new uses of the restricted macros are not allowed." >&2
    status=1
fi

if [ "$status" -ne 0 ]; then
    echo "If a change only removes escapes or macro uses, regenerate with:" >&2
    echo "  MW_UPDATE_UNSAFE_BASELINE=1 scripts/check-unsafe.sh" >&2
    echo "  MW_UPDATE_UNSAFE_MACRO_BASELINE=1 scripts/check-unsafe.sh" >&2
fi
exit "$status"
