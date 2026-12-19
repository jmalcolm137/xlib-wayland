#!/usr/bin/env bash
# ci.sh — the continuous-integration jobs, runnable anywhere with the same
# result: .github/workflows/ci.yml calls this inside an Arch Linux container,
# and so can a developer:
#
#   podman run --rm -v "$PWD:/src:Z" -w /src archlinux:latest \
#       bash -c 'scripts/ci.sh deps && scripts/ci.sh test gcc'
#
# Jobs:
#   deps            install the build and test dependencies (Arch, as root)
#   test CC         release build with CC (gcc or clang), warnings as errors,
#                   then the unit, abi, integration and
#                   clients suites
#   sanitize        ASan + UBSan build; unit and integration suites
#   tsan            ThreadSanitizer build; unit suite
#   lint            shellcheck + generated table drift check
#   coverage        coverage build; unit and integration suites; HTML and
#                   text reports in build-coverage/coverage/
#   apps            build libXt and Open Motif against the shim, then the
#                   motif and clients suites (the nightly job)
#
# Test results: <build>/meson-logs/testlog.junit.xml.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

# Arch Linux package names.  wayland-protocols must include staging/pointer-warp.
DEPS=(
    base-devel meson ninja pkgconf gcc clang
    wayland wayland-protocols libxkbcommon xkeyboard-config cairo pixman
    freetype2 fontconfig ttf-dejavu libxcb libxrender libx11 libxft libxext
    libxfixes libxrandr libxi libxtst libxcursor libxdamage libxcomposite
    libxinerama libxau xorgproto libpng
    python python-pillow gcovr
    # X clients for the clients suite (scripts/run-x11-clients.sh)
    shellcheck
    xterm xorg-xmessage xorg-xlogo xorg-xload xorg-xcalc xorg-xclock
    xorg-xman xorg-xedit xorg-xev xorg-xdpyinfo xorg-xinput xorg-setxkbmap
    # libXt and Open Motif (the apps job)
    curl autoconf automake libtool bison flex byacc xbitmaps libxmu libxpm
)

# Pinned with checksums, as in cde-wayland's versions.lock.
LIBXT_URL=https://www.x.org/releases/individual/lib/libXt-1.3.1.tar.xz
LIBXT_SHA256=e0a774b33324f4d4c05b199ea45050f87206586d81655f8bef4dba434d931288
MOTIF_URL=https://downloads.sourceforge.net/project/motif/Motif%202.3.8%20Source%20Code/motif-2.3.8.tar.gz
MOTIF_SHA256=859b723666eeac7df018209d66045c9853b50b4218cecadb794e2359619ebce7

say() { printf '\n=== %s ===\n' "$*"; }

setup() { # builddir, meson options...
    local dir="$1"; shift
    meson setup "$dir" "$@" --wipe 2>/dev/null || meson setup "$dir" "$@"
    meson compile -C "$dir"
}

run_suites() { # builddir, suites...
    local dir="$1"; shift
    local args=()
    for s in "$@"; do args+=(--suite "$s"); done
    meson test -C "$dir" --print-errorlogs "${args[@]}"
}

fetch() { # url sha256 dest
    local url="$1" sha="$2" dest="$3" tmp
    [ -f "$dest/configure" ] && return 0
    tmp="$(mktemp -d)"
    curl -fsSL --retry 3 "$url" -o "$tmp/src"
    echo "$sha  $tmp/src" | sha256sum -c -
    mkdir -p "$dest"
    tar -xf "$tmp/src" -C "$dest" --strip-components=1
    rm -rf "$tmp"
}

job="${1:-}"; shift || true
case "$job" in
deps)
    # Refresh the signing keys first: a container image's keyring goes stale
    # as packager keys rotate, and then every package fails its signature.
    pacman -Sy --noconfirm archlinux-keyring
    pacman -Su --noconfirm --needed "${DEPS[@]}"
    ;;
test)
    cc="${1:-gcc}"
    say "build ($cc)"
    CC="$cc" setup build-"$cc" -Dbuildtype=release -Dwerror=true
    say "tests"
    run_suites build-"$cc" unit abi integration clients
    ;;
sanitize)
    say "build (ASan + UBSan)"
    setup build-sanitize -Dbuildtype=debug \
        -Db_sanitize=address,undefined -Db_lundef=false
    # Leaks in the X clients the suites run are not ours to fix.
    export ASAN_OPTIONS="detect_leaks=0:halt_on_error=1:abort_on_error=1"
    export UBSAN_OPTIONS="halt_on_error=1:abort_on_error=1:print_stacktrace=1"
    say "tests"
    run_suites build-sanitize unit integration
    ;;
tsan)
    say "build (TSan)"
    setup build-tsan -Dbuildtype=debug \
        -Db_sanitize=thread -Db_lundef=false
    export TSAN_OPTIONS="halt_on_error=1:second_deadlock_stack=1"
    say "tests"
    run_suites build-tsan unit
    ;;
lint)
    say "check rgb_table.h generator drift"
    diff -u src/xlib/rgb_table.h <(python3 scripts/gen-rgb-table.py data/rgb.txt)
    say "Safe C escape-hatch and macro-use ratchet"
    scripts/check-unsafe.sh
    if command -v shellcheck >/dev/null 2>&1; then
        say "shellcheck"
        shellcheck -S warning scripts/xlib-wayland-run scripts/ci.sh \
            scripts/check-unsafe.sh scripts/check-werror.sh scripts/wl-gen.sh \
            tests/with-compositor.sh tests/integration/*.sh \
            tests/abi/check-exports.sh tests/abi/check-xorg.sh
    fi
    say "build option matrix (-Dcde=false and -Dtools=false -Dtests=false)"
    setup build-nocde -Dcde=false -Dtests=false -Dtools=false
    setup build-minimal -Dtools=false -Dtests=false
    ;;
coverage)
    say "build (coverage)"
    setup build-coverage -Dbuildtype=debug -Db_coverage=true
    say "tests"
    run_suites build-coverage unit integration
    say "coverage report"
    mkdir -p build-coverage/coverage
    gcovr --root . --filter src/ --object-directory build-coverage \
        --html-details build-coverage/coverage/index.html \
        --txt build-coverage/coverage/summary.txt \
        --print-summary
    ;;
apps)
    src="${MW_SRC:-$ROOT/build-apps/src}"
    prefix="$ROOT/build-apps/prefix"
    say "build the shim and install it into $prefix"
    setup build-apps/shim -Dbuildtype=release --prefix="$prefix"
    meson install -C build-apps/shim >/dev/null
    say "fetch libXt and Open Motif"
    fetch "$LIBXT_URL" "$LIBXT_SHA256" "$src/libxt"
    fetch "$MOTIF_URL" "$MOTIF_SHA256" "$src/motif"
    say "build libXt and Open Motif against the shim"
    MW_PREFIX="$prefix" MW_SRC="$src" scripts/build-stack.sh
    say "tests"
    MW_APPS_PREFIX="$prefix" run_suites build-apps/shim motif clients
    ;;
*)
    sed -n '2,20p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
    ;;
esac
