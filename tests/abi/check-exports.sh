#!/usr/bin/env bash
# check-exports.sh LIBRARY SYMBOLS-FILE
#   Compare the symbols LIBRARY exports with the committed list.  An export
#   that appears or disappears is an ABI change: either a mistake, or a change
#   to make on purpose by regenerating the list:
#
#     MW_UPDATE_EXPORTS=1 meson test -C build --suite abi
#
#   and committing the diff, which then shows the change in review.
set -euo pipefail
lib="$1" list="$2"
# sort and comm must agree on an order whatever the caller's locale.
export LC_ALL=C

current="$(nm -D --defined-only "$lib" | awk '{print $NF}' | grep -v '^__safec_' | sort -u)"

if [ -n "${MW_UPDATE_EXPORTS:-}" ]; then
    printf '%s\n' "$current" > "$list"
    echo "updated $list ($(wc -l < "$list") symbols)"
    exit 0
fi

[ -f "$list" ] || { echo "no symbol list $list; run with MW_UPDATE_EXPORTS=1" >&2; exit 1; }
added="$(comm -13 "$list" <(printf '%s\n' "$current"))"
removed="$(comm -23 "$list" <(printf '%s\n' "$current"))"
if [ -z "$added" ] && [ -z "$removed" ]; then
    echo "$(basename "$lib"): $(wc -l < "$list") exports match $(basename "$list")"
    exit 0
fi
echo "$(basename "$lib") exports differ from $list:"
[ -n "$added" ] && printf '  + %s\n' $added
[ -n "$removed" ] && printf '  - %s\n' $removed
echo "If this is intended: MW_UPDATE_EXPORTS=1 meson test -C build --suite abi"
exit 1
