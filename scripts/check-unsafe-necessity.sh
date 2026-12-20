#!/usr/bin/env bash
# check-unsafe-necessity.sh — reproducible Safe C diagnostics for the
# remaining three ABI-boundary escapes and the checked lowerings they use.
# Each expect_fail snippet is an alternate checked implementation that Safe C
# rejects with a specific diagnostic; this records why the corresponding
# audited operation in the source cannot be replaced by a checked
# cast/copy/varargs/pointer-retag call without breaking the public ABI.
# Each expect_accept snippet is a checked same-pointee retag (or first-element
# pointer recovery) now used by the tree and must compile under the same
# flags.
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

expect_accept() {
    local name="$1" src="$2"
    local file="$tmp/$name.c" log="$tmp/$name.log"
    printf '%s\n' "$src" >"$file"
    if ! "$SAFECC" "${flags[@]}" "$file" >"$log" 2>&1; then
        echo "FAIL $name: Safe C rejected the checked replacement:" >&2
        sed -n '1,8p' "$log" >&2
        exit 1
    fi
    echo "PASS $name: checked replacement compiles without __unsafe"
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

expect_fail real-xevent-pointer-cast \
    "converting 'XEvent.*can treat memory as the wrong type" \
    $'#include <X11/Xlib.h>\nXAnyEvent *f(XEvent *e) { return (XAnyEvent *)e; }'

expect_fail real-xevent-partial-copy \
    "XEvent.*holds pointers, so it is copied or cleared only whole" \
    $'#include <X11/Xlib.h>\n#include <stddef.h>\nvoid g(XEvent *d, const XAnyEvent *s, size_t n) { __builtin_memcpy(d, s, n); }'

expect_fail real-xlib-terminated-conflict \
    "conflicting '__terminated_by' attribute with the previous function declaration" \
    $'#include <X11/Xlib.h>\nchar *__null_terminated XGetAtomName(Display *d, Atom a);'

expect_fail terminated-to-plain-loss \
    "requires a linear search for the terminator|incompatible result type" \
    $'char *f(char *__null_terminated s) { return s; }'

expect_fail unsafe-forge-single-outside \
    "'__unsafe_forge_single' can switch off Safe C's checks" \
    $'#include <stddef.h>\nvoid *f(void *p) { return __unsafe_forge_single(void *, p); }'

expect_fail unsafe-forge-bidi-outside \
    "'__unsafe_forge_bidi_indexable' can switch off Safe C's checks" \
    $'#include <stddef.h>\nchar *__bidi_indexable g(char *p, size_t n) { return __unsafe_forge_bidi_indexable(char *, p, n); }'

expect_fail unsafe-forge-terminated-outside \
    "'__unsafe_forge_terminated_by' can switch off Safe C's checks" \
    $'#include <stddef.h>\nchar *__null_terminated h(char *p) { return __unsafe_forge_null_terminated(char *, p); }'

expect_fail pointer-bits-memcpy \
    "holds pointers, can forge a pointer" \
    $'#include <stdint.h>\n#include <string.h>\nvoid *f(uintptr_t v) { void *p; memcpy(&p, &v, sizeof p); return p; }'

expect_fail real-xevent-member-access \
    "accessing 'xany' of a union whose members have different types" \
    $'#include <X11/Xlib.h>\nint f(XEvent *e) { return e->xany.type; }'

expect_fail const-removal-for-string-result \
    "removes 'const'" \
    $'char *f(const char *__null_terminated s) { return (char *)s; }'

expect_fail pointer-struct-to-void \
    "holds pointers, and as a 'void \\*'.*forg" \
    $'#include <X11/Xlib.h>\n#include <X11/extensions/XInput2.h>\nvoid f(XGenericEventCookie *c, XIDeviceEvent *e) { c->data = e; }'

expect_fail const-mutable-terminated \
    "removes 'const'" \
    $'#include <X11/Xlib.h>\nchar *__null_terminated f(const char *__null_terminated s) { return (char *__null_terminated)s; }'

expect_fail pointer-type-memcpy-forge \
    "holds pointers, can forge a pointer" \
    $'#include <string.h>\nstruct S { int *p; };\nstruct S *f(char *p) { struct S *q; memcpy(&q, &p, sizeof q); return q; }'

expect_fail va-arg-unsafe-indexable \
    "casts away '__unsafe_indexable' qualifier" \
    $'#include <stdarg.h>\nvoid f(va_list *ap) { void *v = va_arg(*ap, void *); (void)v; }'

expect_fail va-arg-pointer-unsafe-indexable \
    "casts away '__unsafe_indexable' qualifier" \
    $'#include <stdarg.h>\nstruct C;\nvoid f(va_list *ap) { struct C *cb = va_arg(*ap, struct C *); (void)cb; }'

expect_fail xrm-hash-to-db-cast \
    "can treat memory as the wrong type" \
    $'#include <X11/Xresource.h>\nXrmDatabase f(XrmHashTable t) { return (XrmDatabase)t; }'

expect_fail void-to-bidi-indexable \
    "cannot cast from __single pointer to incomplete type 'void \\*__single' to indexable pointer type" \
    $'#include <stddef.h>\nconst unsigned char *__bidi_indexable f(void *p) { return (const unsigned char *__bidi_indexable)p; }'

expect_fail whole-union-copy-member-access \
    "accessing 'xany' of a union whose members have different types" \
    $'#include <X11/Xlib.h>\n#include <string.h>\nint f(const XEvent *src) { XEvent copy; memcpy(&copy, src, sizeof copy); return copy.xany.type; }'

expect_fail va-arg-pointer \
    "'va_arg' can switch off Safe C's checks" \
    $'#include <stdarg.h>\n#include <X11/Xlib.h>\nXIMCallback *f(va_list *ap) { return va_arg(*ap, XIMCallback *); }'

expect_accept same-pointee-list-retag \
    $'#include <string.h>\n#include <wchar.h>\nchar **__null_terminated f(char **__bidi_indexable p) {\n    char **__single first = &p[0];\n    char **__null_terminated q;\n    memcpy(&q, &first, sizeof q);\n    return q;\n}\nwchar_t **__null_terminated g(wchar_t **__bidi_indexable p) {\n    wchar_t **__single first = &p[0];\n    wchar_t **__null_terminated q;\n    memcpy(&q, &first, sizeof q);\n    return q;\n}'

expect_accept same-pointee-string-terminator \
    $'#include <string.h>\nchar *__null_terminated f(char *s) {\n    char *__null_terminated q;\n    memcpy(&q, &s, sizeof q);\n    return q;\n}'

echo "check-unsafe-necessity: all rejected alternatives reproduced; checked lowerings accepted"
