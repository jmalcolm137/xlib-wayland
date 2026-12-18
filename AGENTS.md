# Agent instructions for xlib-wayland

## Keep GCC and Clang `-Werror` green before every push

CI's required `test (gcc)` and `test (clang)` jobs build with
`-Dbuildtype=release -Dwerror=true` on stock GCC and stock Clang. Safe C
annotations and code accepted by `safecc` are not enough: the shipping
compilers must compile the same tree without a single warning.

Before committing or pushing, run:

```sh
scripts/check-werror.sh
```

It configures and builds `build-werror-gcc` and `build-werror-clang` with
`-Dbuildtype=release -Dwerror=true`. Both must succeed. Do not push while
either compiler reports an error.

If you change behaviour, also run the normal test gate:

```sh
meson test -C build-werror-gcc --suite unit --suite abi --suite integration
meson test -C build-werror-gcc --suite clients   # real X clients, when installed
```

`scripts/ci.sh test gcc` and `scripts/ci.sh test clang` are the exact CI jobs
(they add the existing clients and test dependencies); run one when in doubt.

If you touch a public header, exported symbol or Xlib ABI, the `abi` suite is
mandatory. Deliberate export changes use
`MW_UPDATE_EXPORTS=1 meson test -C build-werror-gcc --suite abi` and must
include the resulting `tests/abi/` diff. Never change an existing Xlib
function signature or struct layout to silence a warning; keep client source
and binary compatibility.

## Safe C code must also be ordinary C

The tree is maintained in Safe C (`docs/SAFECC-AUDIT.md`) and checked with
`safecc`, but GCC and Clang are still the CI and release compilers. Porting a
file or editing an annotated helper requires checking both sides:

- Keep `safecc` compatibility if `safecc` is available (`CC=safecc meson setup
  build-safec -Dbuildtype=release` then `meson compile -C build-safec`). Do
  not weaken Safe C bounds/nullability annotations for the stock compilers.
- `mw_forge()` accepts `const void *__unsafe_indexable`; do not cast away
  `const` at call sites to patch over a warning.
- Generated pointer-update statement expressions of the form
  `({ ... __mw_old; })` are only valid when their value is used. When the old
  value is unused (a loop body or `for` increment), write a plain assignment
  instead of leaving an unused expression.
- Do not use/free the old pointer after `realloc(old, ...)`; GCC treats that
  as `-Wuse-after-free` even in the failure branch. Use a fresh allocation
  with copy/free, or a temp that does not use the old pointer afterwards.
- Match the system declaration of public functions in stock builds. Where
  Safe C uses a pointer contract (`__counted_by`) but the system header uses
  an array parameter (for example `XcursorImageHash`), keep the stock
  definition in an `#ifndef __SAFE_C__` branch with the header's exact
  parameter syntax; never alter the public ABI.
- Remove dead static helpers rather than leaving unused functions. Helpers in
  shared test headers that are intentionally optional should be `static
  inline` (see `tests/harness.h`).
- Parameters only consumed by a Safe C forge macro in `safecc` still need a
  `(void)parameter;` for stock `-Wunused-parameter`.
- Guard feature macros such as `_GNU_SOURCE` with `#ifndef` when Meson also
  passes `-D_GNU_SOURCE`. Give macro-local temporaries unique names so nested
  macro expansions do not trigger `-Wshadow`.

## False positives: suppress only the proven narrow case

If a warning is a real defect, fix the code. Only if a diagnostic is a stock
compiler false positive on a Safe C annotation, suppress it narrowly and only
for that compiler/configuration, with a comment explaining why. The existing
example is in `meson.build`: stock Clang gets `-Wno-nullability-completeness`
for `_Nullable` declarations, while `safecc` (which defines `__SAFE_C__`) keeps
its checks. Never add global `-Wno-error`, blanket `-Wno-*`, or remove Safe C
checks.

## Workflow

- Other work may land on `main` while you work; fetch and rebase before
  pushing, then rerun `scripts/check-werror.sh`.
- Keep generated protocol/test artifacts and build directories out of commits.
  Build output belongs in ignored `build-*` directories.
