# Contributing to xlib-wayland

## Building and Testing

```sh
meson setup build --prefix="$HOME/.local/xlib-wayland"
meson compile -C build
meson test -C build --suite unit --suite abi --suite integration
```

All 10 shared libraries compile with `-Wall -Wextra -Wmissing-prototypes -Wshadow`
and hidden default symbol visibility (`gnu_symbol_visibility: 'hidden'`). CI builds
with `-Dwerror=true` on both GCC and Clang, plus ASan/UBSan and TSan.

Before pushing, run `scripts/check-werror.sh` to compile the tree with both stock
compilers using CI's `-Dwerror=true` flags. Safe C (`safecc`) accepts some
constructs that GCC and Clang reject; see `AGENTS.md` for the porting rules and
the narrow policy for suppressing proven false positives.

## ABI & Symbol Policy

- Never export internal `mw_*` symbols without adding them to `src/xlib/libX11.map`
  and `src/xlib/mw_ext.h` (or `src/xft/xftbridge.h`).
- Any deliberate export change must be accompanied by regenerating the ABI lists:
  ```sh
  MW_UPDATE_EXPORTS=1 meson test -C build --suite abi
  ```
- Keep `src/xlib/layout.c` compile-time `offsetof` assertions passing.

## Code Conventions

- **Return values**: internal `mw_*` predicates return C99 `bool`; fallible I/O
  helpers return `0` / `-1` (or count / `-1`); public Xlib entry points follow X11
  conventions.
- **Opcodes**: use `<X11/Xproto.h>` constants (`X_MapWindow`, etc.) rather than
  raw numeric literals.
- **CDE hooks**: keep CDE/Motif-specific desktop policy inside `src/xlib/cde.c`
  gated by `#if MW_ENABLE_CDE` so `-Dcde=false` builds cleanly.
- **Fuzzing**: build with `CC=clang meson setup build-fuzz -Dfuzz=true` to run
  the libFuzzer harnesses under `tests/fuzz/`.
