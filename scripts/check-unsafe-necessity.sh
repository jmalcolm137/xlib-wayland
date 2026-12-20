#!/usr/bin/env bash
# check-unsafe-necessity.sh — reproducible Safe C diagnostics for the
# remaining three ABI-boundary escapes.  Each snippet is an alternate checked
# implementation that Safe C rejects with a specific diagnostic; this records
# why the corresponding audited operation in the source cannot be replaced by
# a checked cast/copy/varargs/pointer-retag call without breaking the public
# ABI.
#
# Run with a Safe C compiler in PATH (or set SAFECC): e.g.
#   SAFECC=safecc scripts/check-unsafe-necessity.sh
set -euo pipefail

SAFECC="${SAFECC:-safecc}"
if ! command -v "$SAFECC" >/dev/null 2>&1; then
    echo "check-unsafe-necessity: $SAFECC not found; skipping" >&2
    exit 77
fi

tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
flags=(-std=gnu11 -O0 -mllvm -safe-c-ownership=false
       -fbounds-safety-relaxed-system-headers -fsyntax-only)

expect_fail() {
    local name="$1" pattern="$2" src="$3"
    local file="$tmp/$name.c" log="$tmp/$name.log"
    printf '%s\n' "$src" >"$file"
    if "$SAFECC" "${flags[@]}" "$file" >"$log" 2>&1; then
        echo "FAIL $name: Safe C accepted the supposedly rejected alternative" >&2
        exit 1
    fi
    if ! grep -qE "$pattern" "$log"; then
        echo "FAIL $name: expected diagnostic /$pattern/:" >&2
        sed -n '1,8p' "$log" >&2
        exit 1
    fi
    echo "PASS $name: $(grep -m1 -E "$pattern" "$log" | sed 's/^.*error: //')"
}

expect_fail pointer-cast \
    "can treat memory as the wrong type" \
    $'struct A { char *p; }; struct B { char *q; };\nstruct B *f(struct A *a) { return (struct B *)a; }'

expect_fail partial-union-copy \
    "holds pointers, so it is copied or cleared only whole" \
    $'#include <stddef.h>\nunion U { int type; struct { int type; char *p; } x; };\nvoid f(union U *d, const void *s, size_t n) { __builtin_memcpy(d, s, n); }'

expect_fail tagged-pointer-union \
    "tag is not checked for a union that holds pointers" \
    $'typedef struct { int tag; union _Tagged_by(tag) { char *a _When(0); int *b _When(1); }; } T;'

expect_fail pointer-to-void-retag \
    "holds pointers.*void \\*|switch|void \\*" \
    $'struct S { int *p; };\nvoid f(void **out, struct S *s) { *out = s; }'

expect_fail va-arg \
    "'va_arg' can switch off Safe C's checks" \
    $'#include <stdarg.h>\nlong f(va_list *ap) { return va_arg(*ap, long); }'

expect_fail integer-pointer-forge \
    "__unsafe_forge_single|__unsafe_indexable|non-pointer to safe pointer" \
    $'#include <stdint.h>\nvoid *f(uintptr_t v) { return (void *)v; }'

expect_fail terminated-redeclaration \
    "conflicting '__terminated_by' attribute with the previous function declaration" \
    $'char **f(void);\nchar **__null_terminated f(void);'

expect_fail bidi-pointer-fat-abi \
    "static assertion failed" \
    $'_Static_assert(sizeof(char *__bidi_indexable) == sizeof(char *), "bidi pointer is not an ABI-compatible single pointer");'

echo "check-unsafe-necessity: all rejected alternatives reproduced"
