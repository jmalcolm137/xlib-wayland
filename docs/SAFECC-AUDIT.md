# Safe C (safec) audit

**Tool:** safe-c 0.5.11 (`safecc`, clang 24), Halcyon `safec-0.5.11-r0.apk`
**Environment:** private Halcyon rootfs (`~/.cache/halcyon-safec-rootfs`,
musl, clang 23) so package builds in the shared cports bldroot are untouched.

## Building in the Halcyon buildroot

The `halcyon-core/xlib-wayland` package builds with `cbuild`, which passes
`-D_GNU_SOURCE` via `tool_flags`.  A plain `meson setup` in the buildroot failed
on `src/wayland/clipboard.c` because musl only declares `strcasestr()` with
`_GNU_SOURCE`.  That is fixed in the source now, so the full build (libraries,
headless compositor, tests) builds in the Halcyon buildroot without extra
flags.

## Building with `safecc`

The migration is complete.  A plain Safe C configuration of the whole tree
builds without diagnostics:

    CC=safecc meson setup build-safec
    ninja -C build-safec

The initial audit of the unported tree produced 12,879 errors across 8,073
unique source locations.  They were Safe C adoption requirements rather than
memory-safety bugs:

| Count | Safe C diagnostic | What adoption needed |
|---:|---|---|
| 3,679 + 806 | `X is not complete here ... move the cast after the struct's definition` | include struct definitions before casts |
| 1,991 | `nothing says how much memory X accesses or keeps` | types files for Wayland, Xlib, pthread, PNG, fontconfig |
| ~1,300 | `converting ... can treat memory as the wrong type` | checked conversions / `__unsafe` wrappers at C ABI boundaries |
| 1,312 | `array subscript on single pointer must use constant index 0` | `__counted_by(n)`/`__bidi_indexable` annotations |
| 453 + 258 | nullable pointer returned / stored in non-null member | `_Nullable` annotations and null checks |
| 306 | union member read as wrong type | tagged-union annotations (`XEvent`, Wayland unions) |
| 169 + 106 | incompatible pointer / nested pointer conversions | annotation of callback signatures |

### Migration approach

- `src/xlib/mw_safe.h` is the checked boundary: `mw_forge()` converts a
  bounds-carrying pointer back to a raw single pointer, `mw_cstr()` handles
  string results, and `mw_memcpy()`/`mw_memset()`/`mw_memcmp()`/`mw_fread()`
  take forged arguments so string literals and counted buffers interoperate
  with libc.
- Struct fields that store borrowed or nullable raw pointers are
  `_Unchecked _Nullable`; public and libc-facing function parameters keep
  their pointer types.
- Function bodies that perform pointer arithmetic are `__unsafe`; individual
  operations that need arithmetic use an explicit
  `(T *__unsafe_indexable)ptr + n` cast and forge the result back.  Array
  subscripts on raw pointers use the same cast.
- Generated Wayland protocol headers are emitted with
  `#pragma clang safe_c legacy`; scanner-generated `.c` code is written to a
  sibling `.inc` and included by a legacy wrapper (`scripts/wl-gen.sh`).
- External dependency headers are included with Meson's
  `include_type: 'system'`.
- The `mw_*` bridge entry points exported by libX11 carry safecc's weak type
  identity markers.  The linker version script exports `__safec_*` for them,
  so libXft and the extension libraries link against libX11.
- The headless compositor pre-includes a patched `wayland-util.h` whose list
  iteration macros use `uintptr_t` offset arithmetic, because the stock
  macros do single-pointer arithmetic in a system header.  The fontconfig
  varargs macros are wrapped in `src/xft/fc_vap.h`, also a legacy boundary.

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

## Pilot: removing `__unsafe`

The compiler-assisted port above is a compatibility checkpoint, not the end
state.  A pilot removed `__unsafe` entirely from two files while keeping the
host tests green:

- `src/xlib/geometry.c` — parses geometry strings through a
  `__null_terminated_to_indexable()` bounded pointer, indexes it with normal
  pointer arithmetic, and marks genuinely optional inputs/outputs `_Nullable`.
- `src/xlib/mw_parse.h` — converts the nullable C string to a bounded pointer
  before calling `strtol()` and keeps the integer clamp checked.

The conversion pattern is: turn a C string into a `__bidi_indexable` pointer
at the boundary, let Safe C check the indexing/arithmetic inside, and annotate
nullability explicitly instead of wrapping the function.  Buffer-heavy modules
will need a span/array type first so lengths travel with the pointers.

`scripts/check-unsafe.sh` is the CI ratchet: per-file counts of the bare
`__unsafe` token are checked against `scripts/unsafe-baseline.txt` in the lint
job, so new escapes fail the build.  Counts can only go down, with an explicit
baseline update in the commit that removes them.  The same script also
discovers every macro whose replacement contains `__unsafe` or an
`__unsafe_forge_*` builtin, directly or through another such macro—including
`MW_UNSAFE_EXPR`, `MW_AT`, `MW_FORGE_PTR`, the `MW_WL_*`/`HC_WL_*` wrappers,
and local aliases such as `RES_AT`, `RENDER_FORGE`, `XRM_CHAR` or
`wl_list_for_each`—and fences per-file use counts against
`scripts/unsafe-macro-baseline.txt`.  New macro uses fail the lint job, and
the macro baseline update refuses any increase.

The ratchet has since moved from 2,703 to 2,542 bare `__unsafe` occurrences.
Fully checked files now include `geometry.c`, `mw_parse.h`, `xinerama.c`
(both implementations), `xdamage.c` (except two raw-event/region edges),
`xfixes.c` (libXfixes facade), `x11xcb.c`, `wakeup.c`, `xcomposite.c`,
`xsync.c`, and almost all of `aliases.c`.  Adding checked fingerprints also
required a small `src/safec-types/` tree for Xlib/Xutil/XCB/epoll contracts.
The remaining work is concentrated in pointer-heavy modules (render, raster,
Wayland clipboard/surface, XIM/XKB, resource parsing and the test tools) and
needs the span/array types described above.

## Adoption notes

- Ownership checking remains disabled with
  `-mllvm -safe-c-ownership=false` while the project's ownership contracts
  are annotated.  Bounds and nullability checks stay enabled.
- `XDisplayImpl.session_fd` remains accessed with `__atomic_*` on a plain
  `int`; declaring the field `_Atomic` makes Safe C reject whole-struct
  zeroing (`calloc`) of `XDisplayImpl`.
- Alignment casts of X property data (`const long *`) and cairo image buffers
  (`uint32_t *`) are kept: Xlib defines format-32 property data as `long`
  arrays, and cairo image buffers are allocated aligned; Safe C cannot see
  those library contracts without types files.  They are confined to
  `__unsafe` bodies.
- `strtok_r` and `data`/`va_arg` uses remain in parser/varargs code; the
  variadic ABI edges use explicit forge helpers rather than types files.

## Test status

- Host build (`build-auto`): 92 passed, 0 failed, 0 skipped (including the
  Motif, NEdit, xev and XV client tests).
- Safe C build (`build-safec`, private Halcyon rootfs with `safecc` 0.5.11):
  full default configuration builds with zero errors, including the headless
  compositor and every test executable.

## Remaining escape inventory (3 bare tokens, 0 macro uses)

`scripts/check-unsafe.sh` now reports 3 direct `__unsafe` tokens and no
macro uses.  Each remaining token is a single consolidated ABI boundary:

| File | Tokens | Reason removal would violate ABI / Safe C limits |
| --- | ---: | --- |
| `src/xlib/mw_safe.h` | 1 | Single audited view/scan builder for the remaining public Xorg ABI raw views: legacy mutable/terminated `char *` returns, raw byte/u32/long buffers, Xrm raw pointer typedefs (`XrmQuarkList`, `XrmBindingList`, `XrmHashTable`, argv), packed Xrm handles and NULLQUARK lists; installed signatures/layouts cannot change. Checked same-pointee pointer-value `memcpy` retags now handle `mw_xlib_cstr`/`mw_xlib_wcsstr`, the string termination contract, and construct NULL-terminated `char **`/`wchar_t **` result lists from their first-element pointer (removing the list forge fields from the unsafe block). `XrmPutFileDatabase` passes its `FILE *` through a thread-local context instead of casting it through the opaque `XPointer` closure (removing the `xrm_file` forge). Duplicate Xrm quark/binding views share one int view, and mutable buffer/const views share one bidi forge per element type, leaving inside the block only const/terminator drops, raw/opaque single pointers, packed Xrm integer/pointer words, bounded bidi views from raw pointer+count pairs, and the sentinel scan. |
| `src/xlib/xim.c` | 1 | Single audited XIM ABI operation covers long/opaque pointer slots and the public varargs reader (`va_arg` itself requires `__unsafe`; the fixed string slot is read directly, while opaque pointer slots restore their declared types inside the block); XIMText is restated as an equivalently laid-out wrapper struct. |
| `src/xlib/mw_event.h` | 1 | Single audited XEvent ABI operation covers the mutable untagged pointer-holding public union member casts (const accessors reuse them), the plain `void *` cookie erasure and the required arm-sized union byte copy (Safe C rejects partial copies of pointer-holding unions); the redundant const union views and cookie forge builtin were removed. |

### Why each remaining operation is unavoidable

The remaining three tokens are not un-reviewed wrappers: each corresponds to a
Safe C rule that rejects the checked alternative for a public Xorg ABI type.
Compiler evidence gathered with `safecc 0.5.11` and `-fbounds-safety-relaxed-system-headers`:

- pointer casts between pointer-holding public types (`XEvent`, `XrmHashTable`,
  `MwArg`/`XIMCallback`): `converting 'XEvent *' to 'XAnyEvent *' can treat
  memory as the wrong type`;
- tagged unions holding pointers: `a tag is not checked for a union that holds
  pointers; use a struct with one field per member` (which would change public
  layout);
- partial union copies: `'XEvent' ... holds pointers, so it is copied or
  cleared only whole: the size must be 'n * sizeof' of it`;
- public untagged union member access: `accessing 'xany' of a union whose
  members have different types can read memory as a pointer it does not hold`;
- legacy mutable/terminated string APIs: `casting ... removes 'const' ...
  could be written` (`const-removal-for-string-result`,
  `const-mutable-terminated`), and returning a terminated pointer requires a
  linear terminator search (`terminated-to-plain-loss`); `mw_abi_str`/
  `mw_abi_cstr` must drop const and/or the terminator at the fixed public ABI;
- copying between unrelated pointer-holding types or through `void *`:
  `which holds pointers, can forge a pointer` (`pointer-type-memcpy-forge`),
  `'XIDeviceEvent' holds pointers, and as a 'void *' ... forging them`
  (`pointer-struct-to-void`), and `can treat memory as the wrong type`
  (`pointer-cast`, `xrm-hash-to-db-cast`);
- varargs: `'va_arg' can switch off Safe C's checks; ... keep it only in code
  marked '__unsafe'` (`va-arg`), and va_arg results carry
  `__unsafe_indexable` qualifiers that cannot initialize a checked single
  pointer (`va-arg-unsafe-indexable`, `va-arg-pointer-unsafe-indexable`);
- integer/pointer retags: `non-pointer to safe pointer conversion is not
  allowed with -fbounds-safety; use '__unsafe_forge_single' or
  '__unsafe_forge_bidi_indexable'` (`integer-pointer-forge`,
  `pointer-bits-memcpy`, `unsafe-forge-*`), and raw `void *` to bidi view
  casts are rejected (`void-to-bidi-indexable`);
- public-list terminators: adding `__terminated_by` to installed Xlib
  declarations reports `conflicting '__terminated_by' attribute with the
  previous function declaration` (`real-xlib-terminated-conflict`,
  `terminated-redeclaration`);
- bounded raw-buffer views: replacing the single-pointer public ABI with
  `__bidi_indexable` changes `sizeof(char *__bidi_indexable)` from 8 to 24
  bytes (`bidi-pointer-fat-abi`, a checked `_Static_assert` fails, proving the
  fat-pointer ABI break);
- whole/partial untagged union copies and direct arm access:
  `real-xevent-pointer-cast`, `real-xevent-member-access`,
  `real-xevent-partial-copy`, `partial-union-copy`, `whole-union-copy-member-access`
  and `tagged-pointer-union`.

The 27 rejected alternatives are reproduced by
`scripts/check-unsafe-necessity.sh` (run with `SAFECC=safecc` in an
environment with the Safe C compiler); every rejected snippet must fail with
the listed diagnostic, while its two `expect_accept` snippets prove the
checked same-pointee list and string retags used by `mw_safe.h` compile
without `__unsafe`.  Per remaining file, the concrete blocking diagnostics are:

- `mw_safe.h`: `real-xlib-terminated-conflict` and `terminated-redeclaration`
  show the stock public Xorg headers cannot be restated with Safe C string
  terminators; `const-removal-for-string-result` and `const-mutable-terminated`
  show legacy mutable/terminated string returns cannot drop const;
  `terminated-to-plain-loss` shows terminator-to-plain conversion requires a
  scan; `pointer-type-memcpy-forge`, `pointer-bits-memcpy`,
  `pointer-to-void-retag`, `xrm-hash-to-db-cast`, `integer-pointer-forge`,
  `void-to-bidi-indexable`, and `unsafe-forge-*` show Xrm handle/raw-word,
  legacy string, and bounded buffer views cannot be expressed by checked casts
  or byte copies; `bidi-pointer-fat-abi` shows replacing raw public pointers
  with `__bidi_indexable` changes pointer size from 8 to 24 bytes.  The checked
  replacements now used for string/list terminators are verified by
  `same-pointee-list-retag` and `same-pointee-string-terminator`.
- `xim.c`: `va-arg` is rejected outside `__unsafe` by the compiler itself,
  and `va-arg-unsafe-indexable`/`va-arg-pointer-unsafe-indexable` show the
  returned slots are `__unsafe_indexable` until forged into checked pointers;
  the public XIM/Xt variadic `long`/`XPointer` slots additionally require the
  `integer-pointer-forge`/`pointer-cast` retags documented above.
- `mw_event.h`: `real-xevent-pointer-cast` and `real-xevent-member-access` show
  casting or directly reading the public untagged `XEvent` union as a member
  is rejected; `real-xevent-partial-copy` rejects arm-sized copies of the
  pointer-holding union; `pointer-struct-to-void` rejects erasing the XI2
  pointer-holding event struct into the public cookie `void *`; `tagged-pointer-union`
  rejects a tagged restatement (whose overlapping arms cannot preserve layout).
  The public `XEvent` union layout is fixed by the Xlib ABI.

The read-only `setlocale(category, NULL)` query used by `mw_locale.c` is
accepted by Safe C and now needs no escape block; its returned static name is
retagged through the shared string view builder.

Current verification: `build-safec`, host build, GCC/Clang `-Werror`, 75/75
meson tests (unit 24/24, ABI 20/20, integration 31/31), and six differential
suites all byte-identical to real Xorg libX11: offline 242 lines, display 621,
extensions 28, core-extra 23, XKB 8, and core-more 71 lines.  The new suites
cover window stacking/gravity/circulate/reparent/focus/error validation,
GC/drawing and double-dash/plane-mask/region clipping, keyboard remapping and
keysym-to-UCS4 tables, IM/IC focus/reset/lookup paths, extension rendering and
XKB allocation/geometry/device helpers.  `check-unsafe.sh` is 3 direct / 0
macro uses; the necessity check reproduces 27 rejected alternatives + 2
accepted checked lowerings.
