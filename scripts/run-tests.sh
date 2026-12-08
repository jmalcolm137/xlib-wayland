#!/usr/bin/env bash
# run-tests.sh — build the shim and run every test suite.
#
# The tests themselves are meson tests (see the suite list in meson.build):
#   unit, abi         always run
#   integration       scenarios against the headless compositor
#                     (tests/integration/*.sh; pixel checks need Pillow)
#   motif, nedit, clients
#                     real Motif programs, NEdit and X clients; each test is
#                     skipped when what it needs is not there
#
# This script only configures, builds and points meson at the optional trees.
# A single test runs with: meson test -C build NAME
#
# Environment:
#   MW_BUILD        build directory (default <repo>/build)
#   MW_APPS_PREFIX  prefix with libXt and Open Motif built against the shim
#                   (scripts/build-stack.sh; default $MW_PREFIX)
#   MW_PREFIX       where the shim is installed for that stack
#                   (default ${TMPDIR:-/tmp}/mw-prefix)
#   MW_SRC          XV and NEdit trees (default ${TMPDIR:-/tmp}/xlib-wayland)
# Extra arguments are passed to meson test (e.g. --suite integration, -j 4).
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
BUILD="${MW_BUILD:-$ROOT/build}"
PREFIX="${MW_PREFIX:-${TMPDIR:-/tmp}/mw-prefix}"
export MW_APPS_PREFIX="${MW_APPS_PREFIX:-$PREFIX}"
export MW_SRC="${MW_SRC:-${TMPDIR:-/tmp}/xlib-wayland}"

say() { printf '\n=== %s ===\n' "$*"; }

say "configure + build"
if [ -f "$BUILD/build.ninja" ]; then
    meson setup "$BUILD" "$ROOT" --prefix="$PREFIX" --reconfigure >/dev/null
else
    meson setup "$BUILD" "$ROOT" --prefix="$PREFIX" >/dev/null
fi
meson compile -C "$BUILD"

# The Motif stack under $PREFIX was linked against an installed shim; keep
# that install current.  (The tests themselves load the libraries from the
# build tree.)
say "install into $PREFIX"
meson install -C "$BUILD" >/dev/null

say "tests"
[ -f "$MW_APPS_PREFIX/lib/libXm.so.4" ] ||
    echo "note: no Motif under $MW_APPS_PREFIX; the motif tests will be skipped"
exec meson test -C "$BUILD" --print-errorlogs "$@"
