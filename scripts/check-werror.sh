#!/usr/bin/env bash
# check-werror.sh — compile with stock GCC and Clang using CI's -Werror flags.
#
# CI's test (gcc) and test (clang) jobs build with -Dbuildtype=release and
# -Dwerror=true. Safe C (safecc) accepts some constructs stock compilers
# reject, so run this after Safe C porting or annotation changes.
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"

for cc in gcc clang; do
    if ! command -v "$cc" >/dev/null 2>&1; then
        echo "check-werror: $cc not found" >&2
        exit 1
    fi
    dir="$ROOT/build-werror-$cc"
    if [ -f "$dir/build.ninja" ]; then
        CC="$cc" meson setup "$dir" "$ROOT" --reconfigure \
            -Dbuildtype=release -Dwerror=true >/dev/null
    else
        CC="$cc" meson setup "$dir" "$ROOT" \
            -Dbuildtype=release -Dwerror=true >/dev/null
    fi
    echo "==> compiling with $cc -Dwerror=true"
    meson compile -C "$dir"
done

echo "check-werror: GCC and Clang -Werror builds passed"
