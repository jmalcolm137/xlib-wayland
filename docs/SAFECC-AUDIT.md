# Safe C (safec) audit

**Tool:** safe-c 0.5.11 (`safecc`, clang 24), Halcyon `safec-0.5.11-r0.apk`
**Environment:** Halcyon Linux buildroot (`~/Projects/cports/bldroot`, musl, clang 23)

## Building in the Halcyon buildroot

The `halcyon-core/xlib-wayland` package builds with `cbuild`, which passes
`-D_GNU_SOURCE` via `tool_flags`.  A plain `meson setup` in the buildroot failed
on `src/wayland/clipboard.c` because musl only declares `strcasestr()` with
`_GNU_SOURCE`.  That is fixed in the source now, so the full build (libraries,
headless compositor, tests) builds in the Halcyon buildroot without extra
flags.

## Building with `safecc`

Installing the `safec` APK into the buildroot and configuring Meson with
`CC=safecc` reaches the Safe C front end but rejects the unported code:

    CC=safecc meson setup build-safec -Dtests=false -Dtools=false
    ninja -C build-safec -k 0

That produced 12,879 errors across 8,073 unique source locations.  They are
Safe C adoption requirements rather than memory-safety bugs:

| Count | Safe C diagnostic | What adoption needs |
|---:|---|---|
| 3,679 + 806 | `X is not complete here ... move the cast after the struct's definition` | include struct definitions before casts |
| 1,991 | `nothing says how much memory X accesses or keeps` | types files for Wayland, Xlib, pthread, PNG, fontconfig |
| ~1,300 | `converting ... can treat memory as the wrong type` | checked conversions / `__unsafe` wrappers at C ABI boundaries |
| 1,312 | `array subscript on single pointer must use constant index 0` | `__counted_by(n)`/`__bidi_indexable` annotations |
| 453 + 258 | nullable pointer returned / stored in non-null member | `_Nullable` annotations and null checks |
| 306 | union member read as wrong type | tagged-union annotations (`XEvent`, Wayland unions) |
| 169 + 106 | incompatible pointer / nested pointer conversions | annotation of callback signatures |

`safecc`'s lifetime-safety analysis on its own (`safe-c`'s clang with
`-Wlifetime-safety -Wlifetime-safety-experimental-invalidation`) reported 10
warnings in the core libraries: 9 are the conservative `realloc()` model (the
code correctly frees the old pointer only when `realloc` returns NULL), and 1
is the stack-buffer-to-heap growth path in `render.c` that checks `placed ==
stack_placed` before `realloc`.

## Suggested changes acted on

`safecc` reports actionable C-level issues mixed with the migration errors.
These were fixed:

- **musl feature macro** — `src/wayland/clipboard.c` defines `_GNU_SOURCE`
  before its first include.
- **`atoi()`/`atol()` undefined for out-of-range numbers** (30 sites) —
  replaced with `mw_parse_int()`/`mw_parse_long()` in `src/xlib/mw_parse.h`
  (saturating `strtol()`, clamped to `int`).
- **GCC/clang `__atomic_*` builtins** (39 sites) — converted to C11
  `<stdatomic.h>` `_Atomic` objects and `atomic_*_explicit` operations.
- **Unchecked allocations and nullable dereferences** — `XSetIconSizes`,
  `XListProperties`, `XGetAtomNames`, `XGetClassHint`, `XGetWindowProperty`'s
  zero-length allocation, XDND MIME list, `xkb_build_map`'s `vmodmap`,
  `XrmQGetResource`'s temporary class list, and XIM preedit feedback.
- **Uninitialized variables** — `XrmParseCommand`'s `argchar` and the
  `wl_list_for_each_safe` iterators in the headless compositor and data-device
  code.
- **Unaligned reply access** — removed the redundant `(CARD32 *)` write in
  `mw_render_build()` (the reply buffer is zeroed first).

## Remaining suggestions (migration, not defects)

- Porting the translation units to Safe C needs the annotations/types files
  above; a file can then opt out of hard spots with `__unsafe`.
- `XDisplayImpl.session_fd` remains accessed with `__atomic_*` on a plain
  `int`; declaring the field `_Atomic` makes Safe C reject whole-struct
  zeroing (`calloc`) of `XDisplayImpl`.
- Alignment casts of X property data (`const long *`) and cairo image buffers
  (`uint32_t *`) are kept: Xlib defines format-32 property data as `long`
  arrays, and cairo image buffers are allocated aligned; Safe C cannot see
  those library contracts without types files.
- `strtok_r` and `data`/`va_arg` uses remain in the parser/varargs code;
  Safe C suggests `text.h` helpers and `__unsafe` wrappers for varargs.

## Test status

- Host build (`build-host`): 90 passed, 2 skipped (xev/XV not installed).
- Halcyon buildroot (`build-halcyon`): full build succeeds; unit suite 17/18,
  with `conformance-ext` dying on SIGILL inside the Halcyon font stack on both
  the unmodified revision and this one.
