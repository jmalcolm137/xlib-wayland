#!/usr/bin/env bash
# check-xorg.sh LIBRARY XORG-SYMBOLS GAPS
#   Compare the symbols LIBRARY exports with what the Xorg library of the same
#   name exports (XORG-SYMBOLS, a committed list; see xorg/README).  Fails when
#     - an Xorg export is missing and not listed in GAPS (the known, accepted
#       gaps: implement it, or list it there on purpose);
#     - a symbol in GAPS is exported after all (take it off the list);
#     - LIBRARY exports a name Xorg does not, other than the private mw_*
#       bridge (a program built against this library would not run on Xorg).
#   After implementing gaps, rewrite GAPS with
#
#     MW_UPDATE_EXPORTS=1 meson test -C build --suite abi
#
#   and commit the diff.
set -euo pipefail
lib="$1" ref="$2" gaps="$3"
export LC_ALL=C

current="$(nm -D --defined-only "$lib" | awk '{print $NF}' | sort -u)"
missing="$(comm -13 <(printf '%s\n' "$current") "$ref")"

if [ -n "${MW_UPDATE_EXPORTS:-}" ]; then
    printf '%s\n' "$missing" | sed '/^$/d' > "$gaps"
    echo "updated $gaps ($(wc -l < "$gaps") gaps)"
    exit 0
fi

[ -f "$gaps" ] || { echo "no gap list $gaps; run with MW_UPDATE_EXPORTS=1" >&2; exit 1; }
unlisted="$(comm -23 <(printf '%s\n' "$missing" | sed '/^$/d') "$gaps")"
stale="$(comm -12 <(printf '%s\n' "$current") "$gaps")"
extra="$(comm -23 <(printf '%s\n' "$current") "$ref" | grep -v '^mw_' || true)"

name="$(basename "$lib")"
if [ -z "$unlisted" ] && [ -z "$stale" ] && [ -z "$extra" ]; then
    echo "$name: $(wc -l < "$ref") Xorg exports, $(wc -l < "$gaps") known gaps, no extras"
    exit 0
fi
[ -n "$unlisted" ] && { echo "$name lacks Xorg exports not in $(basename "$gaps"):"; printf '  - %s\n' $unlisted; }
[ -n "$stale" ] && { echo "$name exports symbols still listed as gaps:"; printf '  + %s\n' $stale; }
[ -n "$extra" ] && { echo "$name exports names Xorg's library does not:"; printf '  ! %s\n' $extra; }
echo "If the gaps changed on purpose: MW_UPDATE_EXPORTS=1 meson test -C build --suite abi"
exit 1
