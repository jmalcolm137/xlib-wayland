/* keymap.c — X keycode/keysym mapping backed by xkbcommon. */
#define _GNU_SOURCE
#include "mw_safe.h"
#include "internal.h"
#include "xlibint_decls.h"

#include <ctype.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <locale.h>
#include <errno.h>
#include <unistd.h>
#include <wchar.h>
#include <X11/Xproto.h>
#include <xkbcommon/xkbcommon-compose.h>

/* Typed views over the XModifierKeymap keycode matrix.  Xorg's public
 * struct only carries the pointer and row width; the shim allocates the
 * matrix separately and frees it in XFreeModifiermap, so no interior-pointer
 * cast is needed while the public layout and ABI stay identical. */
static KeyCode *__bidi_indexable _Nullable modmap_view(XModifierKeymap *m)
{
    if (!m || !m->modifiermap || m->max_keypermod <= 0) return NULL;
    size_t count = (size_t)m->max_keypermod * 8;
    return mw_xlib_bytes_mut(m->modifiermap, count);
}

/* Copy keysyms for one key/group/level out of xkbcommon. */
static int keymap_get_syms(struct xkb_keymap *km,
                           xkb_keycode_t kc, xkb_layout_index_t g,
                           xkb_level_index_t lvl, KeySym *__counted_by(cap) out,
                           int cap)
{
    const xkb_keysym_t *__single _Nullable syms = NULL;
    int n = xkb_keymap_key_get_syms_by_level(km, kc, g, lvl, &syms);
    if (n > cap) n = cap;
    if (n > 0 && syms) {
        const uint32_t *__bidi_indexable sv = mw_xlib_u32_view(syms, (size_t)n);
        for (int i = 0; i < n; i++)
            out[i] = (KeySym)sv[i];
    }
    return n;
}

/* Load the compose table for the current locale, so dead keys and multi-key
 * sequences (dead_acute then e -> é, Multi_key then ... ) resolve to their
 * composed character.  Honours $XCOMPOSEFILE via xkbcommon.
 * xkbcommon's compose constructors and locale strings are an audited external
 * allocation boundary. */
static void mw_compose_init(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->xkb_compose_state || !dp->xkb_ctx) return;

    const char *__null_terminated loc = "C";
    char *__null_terminated _Nullable cur_loc = mw_current_locale(LC_CTYPE);
    if (cur_loc) loc = cur_loc;
    /* An application that never called setlocale() reports "C", which has no
     * compose sequences; fall back to the environment's locale. */
    if (!*loc || strcmp(loc, "C") == 0 || strcmp(loc, "POSIX") == 0) {
        const char *__null_terminated _Nullable e = mw_getenv("LC_CTYPE");
        if (!e || !*e) e = mw_getenv("LANG");
        if (e && *e) loc = e;
    }
    if (!*loc) loc = "C";

    dp->xkb_compose_table = xkb_compose_table_new_from_locale(
        dp->xkb_ctx, loc, XKB_COMPOSE_COMPILE_NO_FLAGS);
    if (dp->xkb_compose_table)
        dp->xkb_compose_state = xkb_compose_state_new(
            dp->xkb_compose_table, XKB_COMPOSE_STATE_NO_FLAGS);
    if (MW_TRACE())
        fprintf(stderr, "MW: compose table %s (locale %s)\n",
                dp->xkb_compose_state ? "loaded" : "absent", loc);
}

static const struct { const char *__null_terminated name; KeySym ks; } ks_table[] = {
#include "keysym_table.h"
};

/* Vendor keysyms (X11/XKeysymDB).  The file is absent on modern systems, but
 * Motif's translation tables reference the osf* names, so we provide them. */
static const struct { const char *__null_terminated name; KeySym ks; } vendor_table[] = {
    { "osfCopy",         0x1004FF02 }, { "osfCut",          0x1004FF03 },
    { "osfPaste",        0x1004FF04 }, { "osfBackTab",      0x1004FF07 },
    { "osfBackSpace",    0x1004FF08 }, { "osfClear",        0x1004FF0B },
    { "osfEscape",       0x1004FF1B }, { "osfAddMode",      0x1004FF31 },
    { "osfPrimaryPaste", 0x1004FF32 }, { "osfQuickPaste",   0x1004FF33 },
    { "osfPageLeft",     0x1004FF40 }, { "osfPageUp",       0x1004FF41 },
    { "osfPageDown",     0x1004FF42 }, { "osfPageRight",    0x1004FF43 },
    { "osfActivate",     0x1004FF44 }, { "osfMenuBar",      0x1004FF45 },
    { "osfLeft",         0x1004FF51 }, { "osfUp",           0x1004FF52 },
    { "osfRight",        0x1004FF53 }, { "osfDown",         0x1004FF54 },
    { "osfEndLine",      0x1004FF57 }, { "osfBeginLine",    0x1004FF58 },
    { "osfEndData",      0x1004FF59 }, { "osfBeginData",    0x1004FF5A },
    { "osfPrevMenu",     0x1004FF5B }, { "osfNextMenu",     0x1004FF5C },
    { "osfPrevField",    0x1004FF5D }, { "osfNextField",    0x1004FF5E },
    { "osfSelect",       0x1004FF60 }, { "osfInsert",       0x1004FF63 },
    { "osfUndo",         0x1004FF65 }, { "osfMenu",         0x1004FF67 },
    { "osfCancel",       0x1004FF69 }, { "osfHelp",         0x1004FF6A },
    { "osfSelectAll",    0x1004FF71 }, { "osfDeselectAll",  0x1004FF72 },
    { "osfReselect",     0x1004FF73 }, { "osfExtend",       0x1004FF74 },
    { "osfRestore",      0x1004FF78 }, { "osfDelete",       0x1004FFFF },
};

/* Lookup and numeric keysym parsing over checked strings. */
KeySym XStringToKeysym(_Xconst char *__null_terminated s)
{
    if (!s) return NoSymbol;
    const char *__bidi_indexable si = __null_terminated_to_indexable(s);
    /* Xlib keysym names are given without the C macro's XK_ prefix; Xorg's
     * XStringToKeysym() treats "XK_a" as unknown, so do not strip it. */
    size_t off = 0;
    for (size_t i = 0; i < sizeof(ks_table) / sizeof(ks_table[0]); i++) {
        const char *__bidi_indexable n = __null_terminated_to_indexable(ks_table[i].name);
        size_t j = 0;
        while (n[j] && si[off + j] && n[j] == si[off + j]) j++;
        if (!n[j] && !si[off + j]) return ks_table[i].ks;
    }
    for (size_t i = 0; i < sizeof(vendor_table) / sizeof(vendor_table[0]); i++) {
        const char *__bidi_indexable n = __null_terminated_to_indexable(vendor_table[i].name);
        size_t j = 0;
        while (n[j] && si[off + j] && n[j] == si[off + j]) j++;
        if (!n[j] && !si[off + j]) return vendor_table[i].ks;
    }
    if (si[off] && !si[off + 1]) return (KeySym)(unsigned char)si[off];
    if (si[off] == 'U' && si[off + 1]) {
        unsigned long cp = 0;
        size_t j = off + 1;
        bool ok = true;
        int digits = 0;
        while (si[j]) {
            int c = (unsigned char)si[j];
            int d = (c >= '0' && c <= '9') ? c - '0'
                  : (c >= 'a' && c <= 'f') ? c - 'a' + 10
                  : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
            if (d < 0 || cp > 0x0fffffffUL) { ok = false; break; }
            cp = cp * 16 + (unsigned long)d;
            digits++;
            j++;
        }
        if (ok && digits > 0 && cp <= 0x10ffff &&
            !(cp < 0x20 || (cp >= 0x7f && cp < 0xa0))) {
            if (cp >= 0x20 && cp <= 0x7e) return (KeySym)cp;
            if (cp >= 0xa0 && cp <= 0xff) return (KeySym)cp;
            return 0x01000000 | (KeySym)cp;
        }
    }
    if (si[off] == '0' && si[off + 1] == 'x' && si[off + 2]) {
        unsigned long v = 0;
        size_t j = off + 2;
        bool ok = true;
        while (si[j]) {
            int c = (unsigned char)si[j];
            int d = (c >= '0' && c <= '9') ? c - '0'
                  : (c >= 'a' && c <= 'f') ? c - 'a' + 10
                  : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
            if (d < 0 || v > 0x0fffffffUL) { ok = false; break; }
            v = v * 16 + (unsigned long)d;
            j++;
        }
        if (ok && v <= 0x1fffffff) return (KeySym)v;
    }
    return NoSymbol;
 }

/* One allocation per generated Unicode keysym name, so pointers never move. */
struct ksname { KeySym ks; char name[12]; };
static pthread_mutex_t ksname_lock = PTHREAD_MUTEX_INITIALIZER;
static struct ksname *__single *__bidi_indexable _Nullable ksnames = NULL;
static size_t knnames, kcap;

/* Returns library-owned strings from the static keysym tables and a locked
 * process-wide Unicode-name cache. */
char *_Nullable XKeysymToString(KeySym ks)
{
    /* Xorg libX11 and xkbcommon report the canonical alias for the one
     * duplicated keysym name whose first keysymdef.h spelling differs. */
    if (ks == (KeySym)0xff7e) return mw_abi_str("ISO_Group_Shift");
    for (size_t i = 0; i < sizeof(ks_table) / sizeof(ks_table[0]); i++)
        if (ks_table[i].ks == ks) return mw_abi_str(ks_table[i].name);
    for (size_t i = 0; i < sizeof(vendor_table) / sizeof(vendor_table[0]); i++)
        if (vendor_table[i].ks == ks) return mw_abi_str(vendor_table[i].name);
    /* An unnamed Unicode keysym prints as "U20AC", as in libX11.  Each name
     * is made once and kept for the life of the process, so the string stays
     * valid (libX11 instead leaks a fresh copy per call). */
    if (ks >= 0x01000100 && ks <= 0x0110ffff) {
        char *__single _Nullable out = NULL;
        pthread_mutex_lock(&ksname_lock);
        for (size_t i = 0; i < knnames && !out; i++) {
            if (!ksnames) break;
            struct ksname *__single ent = ksnames[i];
            if (ent && ent->ks == ks) out = ent->name;
        }
        if (!out) {
            if (knnames >= kcap) {
                size_t ncap = kcap ? kcap * 2 : 16;
                if (ncap > SIZE_MAX / sizeof *ksnames) ncap = 0;
                if (ncap) {
                    struct ksname *__single *__bidi_indexable nn =
                        malloc(ncap * sizeof *nn);
                    if (nn) {
                        if (ksnames)
                            for (size_t i = 0; i < knnames; i++)
                                nn[i] = ksnames[i];
                        free(ksnames);
                        ksnames = nn;
                        kcap = ncap;
                    }
                }
            }
            struct ksname *__single _Nullable e = NULL;
            if (knnames < kcap) e = malloc(sizeof *e);
            if (e && ksnames) {
                unsigned long cp = ks & 0xffffff;
                e->ks = ks;
                if (cp > 0xffff)
                    snprintf(e->name, sizeof e->name, "U%08lX", cp);
                else
                    snprintf(e->name, sizeof e->name, "U%04lX", cp);
                ksnames[knnames++] = e;
                out = e->name;
            }
        }
        pthread_mutex_unlock(&ksname_lock);
        return out;
    }
    return NULL;
}

/* Initializes xkbcommon keymap/state and the display's legacy XKB slots;
 * xkbcommon constructors take unannotated rule structs/string buffers. */
void mw_keymap_init(Display *d, const char *__null_terminated _Nullable keymap_str)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->keymap_inited) return;
    dp->xkb_ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!dp->xkb_ctx) return;
    struct xkb_rule_names names = { 0 };
    if (keymap_str) {
        dp->xkb_keymap = xkb_keymap_new_from_string(
            dp->xkb_ctx, keymap_str, XKB_KEYMAP_FORMAT_TEXT_V1,
            XKB_KEYMAP_COMPILE_NO_FLAGS);
    } else {
        dp->xkb_keymap = xkb_keymap_new_from_names(dp->xkb_ctx, &names,
                                                   XKB_KEYMAP_COMPILE_NO_FLAGS);
    }
    if (dp->xkb_keymap)
        dp->xkb_state = xkb_state_new(dp->xkb_keymap);
    mw_compose_init(d);
    dp->keymap_inited = 1;
    mw_update_modmap(d);
}

/* Maps the compositor keymap fd and hands raw mapped bytes to xkbcommon's
 * buffer constructor; mmap/munmap and keymap replacement ordering are audited. */
void mw_keymap_init_fd(Display *d, int fd, uint32_t size, uint32_t format)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 || fd < 0) return;
    /* The keymap comes from the compositor; bound its size, and never hand
     * xkbcommon a buffer as a C string -- a keymap without a terminating NUL
     * would be read past the end of the received bytes. */
    if (size == 0 || size > (16u << 20)) return;
    char *__single _Nullable map = malloc(size);
    if (!map) return;
    unsigned char *__bidi_indexable mapv = mw_xlib_bytes_mut(map, size);
    size_t got = 0;
    while (got < size) {
        _Slice(unsigned char, dst, mapv, got, size - got);
        (void)dst_n;
        ssize_t n = pread(fd, dst, dst_n, (off_t)got);
        if (n < 0) {
            if (errno == EINTR) continue;
            free(map);
            return;
        }
        if (n == 0) break;
        got += (size_t)n;
    }
    if (!dp->xkb_ctx) dp->xkb_ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!dp->xkb_ctx) { free(map); return; }
    size_t klen = 0;
    while (klen < got && mapv[klen] != 0) klen++;
    /* Compile before replacing: on failure keep the working keymap rather
     * than leave xkb_state pointing at a freed one. */
    struct xkb_keymap *__single _Nullable km =
        xkb_keymap_new_from_buffer(dp->xkb_ctx, map, klen,
                                   XKB_KEYMAP_FORMAT_TEXT_V1,
                                   XKB_KEYMAP_COMPILE_NO_FLAGS);
    free(map);
    struct xkb_state *__single _Nullable st = km ? xkb_state_new(km) : NULL;
    if (!st) {
        if (km) xkb_keymap_unref(km);
        return;
    }
    if (dp->xkb_keymap) xkb_keymap_unref(dp->xkb_keymap);
    if (dp->xkb_state) xkb_state_unref(dp->xkb_state);
    dp->xkb_keymap = km;
    dp->xkb_state = st;
    mw_compose_init(d);
    dp->keymap_inited = 1;
    /* The modifier map built from the default keymap at XOpenDisplay is stale
     * now (swapped Ctrl/Caps, another layout): rebuild it from this one. */
    free(dp->modmap);
    dp->modmap = NULL;
    mw_update_modmap(d);
}

void mw_keymap_fini(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->xkb_state) xkb_state_unref(dp->xkb_state);
    if (dp->xkb_lookup_state) xkb_state_unref(dp->xkb_lookup_state);
    dp->xkb_lookup_state = NULL;
    dp->xkb_lookup_keymap = NULL;
    if (dp->xkb_keymap) xkb_keymap_unref(dp->xkb_keymap);
    if (dp->xkb_ctx) xkb_context_unref(dp->xkb_ctx);
    if (dp->xkb_compose_state) { xkb_compose_state_unref(dp->xkb_compose_state); dp->xkb_compose_state = NULL; }
    if (dp->xkb_compose_table) { xkb_compose_table_unref(dp->xkb_compose_table); dp->xkb_compose_table = NULL; }
    if (dp->modmap) { free(dp->modmap); dp->modmap = NULL; }
    dp->xkb_state = NULL; dp->xkb_keymap = NULL; dp->xkb_ctx = NULL;
    dp->modmap = NULL; dp->keymap_inited = 0;
 }

/* ------------------------------------------------- modifier state <-> xkb
 *
 * An X key event's state is the effective modifier state: the eight core
 * modifiers (Shift, Lock, Control, Mod1-Mod5: Num Lock is usually Mod2, AltGr
 * Mod5) plus the group in bits 13-14.  xkbcommon names the core modifiers
 * "Shift" ... "Mod5", so the two map by name. */
static const char *const core_mod_names[8] = {
    XKB_MOD_NAME_SHIFT, XKB_MOD_NAME_CAPS, XKB_MOD_NAME_CTRL, "Mod1",
    "Mod2", "Mod3", "Mod4", "Mod5"
};

static void ensure_mod_indices(XDisplayImpl *dp)
{
    if (dp->xkb_mod_keymap == dp->xkb_keymap) return;
    for (int i = 0; i < 8; i++)
        dp->xkb_mod_idx[i] = dp->xkb_keymap
            ? xkb_keymap_mod_get_index(dp->xkb_keymap, core_mod_names[i])
            : XKB_MOD_INVALID;
    dp->xkb_mod_keymap = dp->xkb_keymap;
 }

/* The core state (modifiers and group) of an xkb state. */
unsigned int mw_core_state(Display *d, struct xkb_state *st)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!st || !dp->xkb_keymap) return 0;
    ensure_mod_indices(dp);
    xkb_mod_mask_t eff = xkb_state_serialize_mods(st, XKB_STATE_MODS_EFFECTIVE);
    unsigned int m = 0;
    for (int i = 0; i < 8; i++) {
        xkb_mod_index_t idx = dp->xkb_mod_idx[i];
        if (idx != XKB_MOD_INVALID && (eff & (1u << idx))) m |= 1u << i;
    }
    xkb_layout_index_t g = xkb_state_serialize_layout(st, XKB_STATE_LAYOUT_EFFECTIVE);
    return m | ((g & 3u) << 13);
 }

/* A private xkb state set from a core state: what a key means under it. */
static struct xkb_state *_Nullable lookup_state(Display *d, unsigned int state)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->xkb_keymap) return NULL;
    ensure_mod_indices(dp);
    if (dp->xkb_lookup_state && dp->xkb_lookup_keymap != dp->xkb_keymap) {
        xkb_state_unref(dp->xkb_lookup_state);
        dp->xkb_lookup_state = NULL;
    }
    if (!dp->xkb_lookup_state) {
        dp->xkb_lookup_state = xkb_state_new(dp->xkb_keymap);
        dp->xkb_lookup_keymap = dp->xkb_keymap;
        if (!dp->xkb_lookup_state) return NULL;
    }
    xkb_mod_mask_t mods = 0;
    for (int i = 0; i < 8; i++) {
        if (!(state & (1u << i))) continue;
        xkb_mod_index_t idx = dp->xkb_mod_idx[i];
        if (idx != XKB_MOD_INVALID) mods |= 1u << idx;
    }
    xkb_state_update_mask(dp->xkb_lookup_state, mods, 0, 0, 0, 0,
                          (state >> 13) & 3u);
    return dp->xkb_lookup_state;
 }

/* The keysym a key produces under a core state, through the keymap's key
 * types (Caps Lock on letters, Num Lock on the keypad, AltGr levels). */
KeySym mw_keysym_for_state(Display *d, KeyCode kc, unsigned int state)
{
    struct xkb_state *__single st = ((struct xkb_state *__single)(lookup_state(d, state)));
    if (!st) return NoSymbol;
    return (KeySym)xkb_state_key_get_one_sym(st, (xkb_keycode_t)kc);
 }

/* The core modifiers a key's translation used under `state`. */
static unsigned int consumed_core(Display *d, KeyCode kc, unsigned int state)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    struct xkb_state *__single st = ((struct xkb_state *__single)(lookup_state(d, state)));
    if (!st) return 0;
    unsigned int m = 0;
    for (int i = 0; i < 8; i++) {
        xkb_mod_index_t idx = dp->xkb_mod_idx[i];
        if (idx != XKB_MOD_INVALID &&
            xkb_state_mod_index_is_consumed(st, (xkb_keycode_t)kc, idx) == 1)
            m |= 1u << i;
    }
    return m;
 }

/* One entry of the core keysym table, laid out as Xorg's X server does:
 * G1L1 G1L2 G2L1 G2L2 G1L3 G1L4 G2L3 G2L4.  A key with one group repeats it
 * for group 2. */
#define MW_CORE_SYMS_PER_KEY 7
static KeySym core_sym(Display *d, KeyCode kc, int index)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (index < 0 || index >= MW_CORE_SYMS_PER_KEY) return NoSymbol;
    if (dp->key_override_valid[kc])
        return dp->key_override[(int)kc * MW_CORE_SYMS_PER_KEY + index];
    if (!dp->xkb_keymap) return NoSymbol;
    static const int grp[7] = { 0, 0, 1, 1, 0, 0, 1 };
    static const int lvl[7] = { 0, 1, 0, 1, 2, 3, 2 };
    xkb_keycode_t key = (xkb_keycode_t)kc;
    xkb_layout_index_t ng = xkb_keymap_num_layouts_for_key(dp->xkb_keymap, key);
    if (ng == 0) return NoSymbol;
    xkb_layout_index_t g = (xkb_layout_index_t)(grp[index] % ng);
    KeySym syms[8];
    int n = keymap_get_syms(dp->xkb_keymap, key, g, (xkb_level_index_t)lvl[index], syms, 8);
    return n > 0 ? syms[0] : NoSymbol;
 }

/* Real libX11's deprecated XKeycodeToKeysym maps indices 0..3 to (group,
 * level) pairs without wrapping past the available keyboard groups. */
static KeySym core_sym_group(Display *d, KeyCode kc, int group, int level)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->key_override_valid[kc] && group >= 0 && level >= 0) {
        int idx = -1;
        if (group == 0) {
            static const int lv0[4] = { 0, 1, 4, 5 };
            if (level < 4) idx = lv0[level];
        } else if (group == 1) {
            static const int lv1[3] = { 2, 3, 6 };
            if (level < 3) idx = lv1[level];
        }
        if (idx >= 0)
            return dp->key_override[(int)kc * MW_CORE_SYMS_PER_KEY + idx];
    }
    if (!dp->xkb_keymap || group < 0 || level < 0) return NoSymbol;
    if ((xkb_layout_index_t)group >= xkb_keymap_num_layouts(dp->xkb_keymap))
        return NoSymbol;
    KeySym syms[8];
    int n = keymap_get_syms(dp->xkb_keymap, (xkb_keycode_t)kc,
                            (xkb_layout_index_t)group,
                            (xkb_level_index_t)level, syms, 8);
    return n > 0 ? syms[0] : NoSymbol;
 }

static KeySym keysym_index(Display *d, KeyCode kc, int index)
{
    if (index >= 0 && index <= 3)
        return core_sym_group(d, kc, index >> 1, index & 1);
    return core_sym(d, kc, index);
 }

KeySym mw_keycode_to_keysym(Display *d, KeyCode kc, int index)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->key_override_valid[kc] &&
        index >= 0 && index < MW_CORE_SYMS_PER_KEY)
        return dp->key_override[(int)kc * MW_CORE_SYMS_PER_KEY + index];
    if (!dp->xkb_keymap) return NoSymbol;
    KeySym syms[8];
    int n = keymap_get_syms(dp->xkb_keymap, (xkb_keycode_t)kc, 0,
                            (xkb_level_index_t)index, syms, 8);
    if (n <= 0) return NoSymbol;
    return syms[0];
 }

KeySym XKeycodeToKeysym(Display *d, KeyCode kc, int index)
{  return keysym_index(d, kc, index);  }

KeySym XLookupKeysym(XKeyEvent *event, int index)
{  return keysym_index(event->display, event->keycode, index);  }

KeyCode mw_keysym_to_keycode(Display *d, KeySym ks)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->xkb_keymap) return 0;
    for (xkb_keycode_t kc = 8; kc <= 255; kc++) {
        for (int level = 0; level < 4; level++) {
            KeySym syms[8];
            int n = keymap_get_syms(dp->xkb_keymap, kc, 0,
                                    (xkb_level_index_t)level, syms, 8);
            for (int i = 0; i < n; i++)
                if (syms[i] == ks) return (KeyCode)kc;
        }
    }
    return 0;
 }

KeyCode XKeysymToKeycode(Display *d, KeySym ks)
{  return mw_keysym_to_keycode(d, ks);  }

int XDisplayKeycodes(Display *d, int *min, int *max)
{
    *min = MWD(d)->min_keycode;
    *max = MWD(d)->max_keycode;
    return 1;
 }

KeySym *XGetKeyboardMapping(Display *d, KeyCode first, int count, int *nkeys)
{
    if (count <= 0) { if (nkeys) *nkeys = 0; return NULL; }
    int per = MW_CORE_SYMS_PER_KEY;
    KeySym *__bidi_indexable out = calloc((size_t)count * per, sizeof(KeySym));
    if (!out) { if (nkeys) *nkeys = 0; return NULL; }
    for (int i = 0; i < count; i++) {
        int kc = first + i;
        if (kc > 255) break;
        for (int j = 0; j < per; j++)
            out[i * per + j] = core_sym(d, (KeyCode)kc, j);
    }
    if (nkeys) *nkeys = per;
    return out;
 }

/* Builds the legacy XModifierKeymap layout (public struct plus keycode
 * matrix) from xkb key symbols. */
void mw_update_modmap(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->modmap || !dp->xkb_keymap) return;

    /* Map each modifier index to the keycodes that carry it, derived from the
     * keysyms of those keys.  Xt turns an event's state mask back into
     * keycodes through this map when it matches modifiers in a translation
     * ("Ctrl<Key>a"), so an entry holding the wrong keycode means no Ctrl+key
     * binding can ever fire -- which is how Ctrl+A/C/V (select all, copy,
     * paste) silently degraded to inserting the plain character. */
    const int per = 4;
    XModifierKeymap *__single m = ((XModifierKeymap *__single)(calloc(1, sizeof(*m))));
    if (!m) return;
    KeyCode *__single _Nullable mm = calloc(8 * (size_t)per, sizeof(KeyCode));
    if (!mm) { free(m); return; }
    m->max_keypermod = per;
    m->modifiermap = mm;
    KeyCode *__bidi_indexable map = modmap_view(m);
    if (!map) { free(mm); free(m); return; }
    for (int i = 0; i < 8 * per; i++) map[(size_t)i] = 0;
    int used[8] = {0};

    for (xkb_keycode_t kc = 8; kc <= 255; kc++) {
        int idx = -1;
        xkb_layout_index_t layouts =
            xkb_keymap_num_layouts_for_key(dp->xkb_keymap, kc);
        for (xkb_layout_index_t g = 0; g < layouts && idx < 0; g++) {
            xkb_level_index_t levels =
                xkb_keymap_num_levels_for_key(dp->xkb_keymap, kc, g);
            for (xkb_level_index_t lvl = 0; lvl < levels && idx < 0; lvl++) {
                KeySym syms[8];
                int n = keymap_get_syms(dp->xkb_keymap, kc, g, lvl, syms, 8);
                for (int k = 0; k < n && idx < 0; k++) {
                    switch (syms[k]) {
                    case XK_Shift_L: case XK_Shift_R:
                        idx = ShiftMapIndex; break;
                    case XK_Caps_Lock:
                        idx = LockMapIndex; break;
                    case XK_Control_L: case XK_Control_R:
                        idx = ControlMapIndex; break;
                    case XK_Alt_L: case XK_Alt_R:
                    case XK_Meta_L: case XK_Meta_R:
                        idx = Mod1MapIndex; break;
                    case XK_Num_Lock:
                        idx = Mod2MapIndex; break;
                    case XK_ISO_Level5_Shift:
                    case XK_ISO_Level5_Latch:
                    case XK_ISO_Level5_Lock:
                        idx = Mod3MapIndex; break;
                    case XK_Super_L: case XK_Super_R:
                        idx = Mod4MapIndex; break;
                    case XK_ISO_Level3_Shift:
                    case XK_Mode_switch:
                        idx = Mod5MapIndex; break;
                    default: break;
                    }
                }
            }
        }
        if (idx >= 0 && used[idx] < per)
            map[(size_t)idx * (size_t)per + (size_t)used[idx]++] = (KeyCode)kc;
    }
    dp->modmap = m;
 }
/* Copies the XModifierKeymap representation into a caller-owned struct and
 * keycode matrix. */
XModifierKeymap *_Nullable XGetModifierMapping(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    mw_update_modmap(d);
    if (!dp->modmap) return NULL;
    int per = dp->modmap->max_keypermod;
    size_t total = (size_t)per * 8;
    XModifierKeymap *__single m = ((XModifierKeymap *__single)(calloc(1, sizeof(*m))));
    if (!m) return NULL;
    KeyCode *__single _Nullable mm = NULL;
    if (total) {
        mm = calloc(total, sizeof(KeyCode));
        if (!mm) { free(m); return NULL; }
    }
    m->max_keypermod = per;
    m->modifiermap = mm;
    KeyCode *__bidi_indexable dst = modmap_view(m);
    KeyCode *__bidi_indexable src = modmap_view(dp->modmap);
    if (total && (!dst || !src)) { free(mm); free(m); return NULL; }
    if (dst && src)
        for (size_t i = 0; i < total; i++)
            dst[i] = src[i];
    return m;
 }

int XSetModifierMapping(Display *d, XModifierKeymap *m)
{  (void)d; (void)m; return MappingSuccess;  }
int XFreeModifiermap(XModifierKeymap *m)
{  if (m) { free(m->modifiermap); free(m); } return 1;  }

unsigned int mw_keysym_to_modmask(Display *d, KeySym ks)
{
    switch (ks) {
    case XK_Shift_L: case XK_Shift_R: return ShiftMask;
    case XK_Control_L: case XK_Control_R: return ControlMask;
    case XK_Meta_L: case XK_Meta_R: return Mod1Mask;
    case XK_Alt_L: case XK_Alt_R: return Mod1Mask;
    case XK_Super_L: case XK_Super_R: return Mod4Mask;
    case XK_Caps_Lock: return LockMask;
    default: (void)d; return 0;
    }
 }

static pthread_mutex_t xmodifiers_lock = PTHREAD_MUTEX_INITIALIZER;
static char *__null_terminated _Nullable xmodifiers_cur = NULL;
static char xmodifiers_empty[] = "";

/* Case pairs for every script xkbcommon knows (Latin-1/2/3/4, Greek,
 * Cyrillic, Armenian, Unicode keysyms ...), not just ASCII. */
void XConvertCase(KeySym sym, KeySym *lower, KeySym *upper)
{
    /* libX11 folds Unicode Latin-1 keysyms (0x01000000..0x010000ff) into
     * Latin-1 before case conversion. */
    if (sym >= 0x01000000 && sym <= 0x010000ff)
        sym &= 0xff;
    *lower = (KeySym)xkb_keysym_to_lower((xkb_keysym_t)sym);
    *upper = (KeySym)xkb_keysym_to_upper((xkb_keysym_t)sym);
 }

int XRefreshKeyboardMapping(XMappingEvent *e)
{  (void)e; return 1;  }

int mw_change_keyboard_mapping(Display *d, int first_keycode,
                               int keysyms_per_keycode,
                               KeySym *__counted_by((size_t)nkeycodes * (size_t)keysyms_per_keycode) keysyms,
                               int nkeycodes)
{
    if (!d || !keysyms || first_keycode < 8 || keysyms_per_keycode <= 0 ||
        nkeycodes <= 0)
        return 0;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (int i = 0; i < nkeycodes; i++) {
        int kc = first_keycode + i;
        if (kc < 8 || kc > 255) {
            mw_deliver_error(d, BadValue, X_ChangeKeyboardMapping, 0,
                             (XID)first_keycode, 0);
            return 0;
        }
        dp->key_override_valid[kc] = 1;
        for (int j = 0; j < MW_CORE_SYMS_PER_KEY; j++) {
            dp->key_override[kc * MW_CORE_SYMS_PER_KEY + j] =
                j < keysyms_per_keycode
                    ? keysyms[(size_t)i * (size_t)keysyms_per_keycode + (size_t)j]
                    : NoSymbol;
        }
    }
    /* libX11 builds and sends the request but always returns 0. */
    return 0;
 }

/* Returns the effective X locale modifier list, or NULL only on failure.
 *
 * This used to return NULL unconditionally, which is the failure return: Xlib
 * then prints "X locale modifiers not supported, using default", and callers
 * that build a localised path from the result -- Motif's Mrm file lookup in the
 * i18n demos, for instance -- lose the locale component.  We have no input
 * method, so the honest answer is the empty string (or whatever was asked for,
 * or $XMODIFIERS when asked to use the default). */
/* As in libX11: NULL queries the current modifiers without changing them,
 * "" takes them from $XMODIFIERS, anything else sets them.  Returns the
 * current modifiers (owned here). */
/* Locked process-wide XMODIFIERS cache returns library-owned mutable string
 * storage; the raw static pointer/string lifetime stays audited. */
char *_Nullable XSetLocaleModifiers(_Xconst char *__null_terminated _Nullable mods)
{
    pthread_mutex_lock(&xmodifiers_lock);
    if (!mods) {
        char *__single _Nullable ret = xmodifiers_empty;
        if (xmodifiers_cur)
            ret = mw_abi_str(xmodifiers_cur);
        pthread_mutex_unlock(&xmodifiers_lock);
        return ret;
    }
    const char *__null_terminated want = mods;
    if (!*mods) {
        const char *__null_terminated _Nullable e = mw_getenv("XMODIFIERS");
        want = e ? e : "";
    }
    char *__null_terminated _Nullable n = mw_strdup_term(want);
    if (!n) {
        pthread_mutex_unlock(&xmodifiers_lock);
        return NULL;
    }
    free(xmodifiers_cur);
    xmodifiers_cur = n;
    pthread_mutex_unlock(&xmodifiers_lock);
    return mw_abi_str(n);
}
Bool XSupportsLocale(void)
{  return True;  }

/* Reference Xlib's XkbToControl(): fold a printable character into the
 * control code a Ctrl-modified key produces. */
static int mw_to_control(int c)
{
    if ((c >= '@' && c < 0x7f) || c == ' ')
        return c & 0x1f;
    if (c == '2') return 0x00;
    if (c >= '3' && c <= '7') return c - ('3' - 0x1b);
    if (c == '8') return 0x7f;
    if (c == '/') return '_' & 0x1f;
    return c;
 }

/* Reads the legacy XKeyEvent struct, runs xkb compose/UTF-8 conversion and
 * writes caller char buffers with checked length/index operations. */
int XLookupString(XKeyEvent *event,
                  char *__counted_by_or_null(nbytes) buffer, int nbytes,
                  KeySym *_Nullable keysym, XComposeStatus *_Nullable status)
{
    (void)status;
    Display *__single d = ((Display *__single)(event->display));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    struct xkb_state *__single _Nullable st = lookup_state(d, event->state);
    KeySym ks = NoSymbol;
    if (st)
        ks = (KeySym)xkb_state_key_get_one_sym(st, (xkb_keycode_t)event->keycode);
    if (keysym) *keysym = ks;

    static __thread struct {
        Display *_Unchecked _Nullable d; unsigned long serial; Time time; unsigned int keycode;
        int status; KeySym ks; char text[64]; int len;
    } fed;
    bool same = fed.d == d && fed.serial == event->serial &&
                fed.time == event->time && fed.keycode == event->keycode;
    if (event->type == KeyPress && same && fed.status != XKB_COMPOSE_NOTHING) {
        if (fed.status == XKB_COMPOSE_COMPOSING) return 0;
        if (fed.status == XKB_COMPOSE_COMPOSED) {
            if (keysym && fed.ks != XKB_KEY_NoSymbol) *keysym = fed.ks;
            int len = fed.len < nbytes ? fed.len : nbytes;
            if (len > 0 && buffer)
                for (int i = 0; i < len; i++)
                    buffer[i] = fed.text[i];
            return len;
        }
    }
    if (dp->xkb_compose_state && event->type == KeyPress && !same &&
        !(event->state & ControlMask) && !(event->state & Mod1Mask)) {
        fed.d = d; fed.serial = event->serial; fed.time = event->time;
        fed.keycode = event->keycode; fed.status = XKB_COMPOSE_NOTHING;
        fed.ks = XKB_KEY_NoSymbol;
        xkb_compose_state_feed(dp->xkb_compose_state, ks);
        switch (xkb_compose_state_get_status(dp->xkb_compose_state)) {
        case XKB_COMPOSE_COMPOSING:
            fed.status = XKB_COMPOSE_COMPOSING;
            if (MW_TRACE())
                fprintf(stderr, "MW: composing ks=0x%lx\n", (unsigned long)ks);
            return 0;
        case XKB_COMPOSE_COMPOSED: {
            char cbuf[64];
            int r = xkb_compose_state_get_utf8(dp->xkb_compose_state,
                                               cbuf, sizeof cbuf);
            KeySym cks = (KeySym)xkb_compose_state_get_one_sym(dp->xkb_compose_state);
            xkb_compose_state_reset(dp->xkb_compose_state);
            if (r > 0) {
                if (r > (int)sizeof fed.text) r = (int)sizeof fed.text;
                fed.status = XKB_COMPOSE_COMPOSED;
                fed.ks = cks;
                for (int i = 0; i < r; i++) fed.text[i] = cbuf[i];
                fed.len = r;
                if (keysym && cks != XKB_KEY_NoSymbol) *keysym = cks;
                int len = r < nbytes ? r : nbytes;
                if (len > 0 && buffer)
                    for (int i = 0; i < len; i++)
                        buffer[i] = cbuf[i];
                if (MW_TRACE()) {
                    fprintf(stderr, "MW: composed '");
                    for (int i = 0; i < r; i++)
                        fputc(cbuf[i], stderr);
                    fprintf(stderr, "' n=%d\n", len);
                }
                return len;
            }
            break;
        }
        case XKB_COMPOSE_CANCELLED:
        case XKB_COMPOSE_NOTHING:
        default:
            break;
        }
    }

    int ch = -1;
    if ((ks >= XK_BackSpace && ks <= XK_Clear) ||
        ks == XK_Return || ks == XK_Escape ||
        ks == XK_KP_Space || ks == XK_KP_Tab || ks == XK_KP_Enter ||
        (ks >= XK_KP_Multiply && ks <= XK_KP_9) ||
        ks == XK_KP_Equal || ks == XK_Delete) {
        ch = (ks == XK_KP_Space) ? (XK_space & 0x7F) : (int)(ks & 0x7F);
    } else if (ks >= 0x20 && ks < 0x100) {
        ch = (int)ks;
    }

    int n = 0;
    if (ch >= 0) {
        if (event->state & ControlMask) ch = mw_to_control(ch);
        if (nbytes > 0 && buffer) { buffer[0] = (char)ch; n = 1; }
    } else if (st) {
        /* xkb_state_key_get_utf8() returns the byte length excluding NUL. */
        char buf[64];
        int r = xkb_state_key_get_utf8(st, (xkb_keycode_t)event->keycode,
                                       buf, sizeof buf);
        if (r > 0) {
            int len = r < (int)sizeof buf - 1 ? r : (int)sizeof buf - 1;
            if (len > nbytes) len = nbytes;
            if (len > 0 && buffer)
                for (int i = 0; i < len; i++)
                    buffer[i] = buf[i];
            n = len;
        }
    }
    if (MW_TRACE())
        fprintf(stderr, "MW: XLookupString kc=%u ks=0x%lx n=%d\n",
                event->keycode, (unsigned long)ks, n);
    return n;
}

MW_EXPORT int XkbLookupKeySym(Display *d, KeyCode kc, unsigned int state,
                    unsigned int *state_out, KeySym *sym)
{
    KeySym ks = mw_keysym_for_state(d, kc, state);
    if (state_out) *state_out = consumed_core(d, kc, state);
    if (sym) *sym = ks;
    return ks != NoSymbol;
 }

MW_EXPORT int XkbLookupKeyBinding(Display *d, KeySym ks, unsigned int st,
                                  char *buf, int n, int *nret)
{  (void)d; (void)ks; (void)st; (void)buf; (void)n; if (nret) *nret = 0; return 0;  }

#include "keysym_ucs4.h"

/* Xorg libX11 maps keysyms to Unicode with the X11 keysym compatibility
 * tables rather than xkbcommon's keysym rules: control codes 1..0xff map to
 * themselves, legacy keysyms 0x100..0x20ac use the X11 table, function and
 * unassigned keysyms map to zero, and Unicode keysyms (0x01000000 range)
 * strip the prefix. */
static unsigned int keysym_legacy_ucs4(unsigned long ks)
{
    size_t lo = 0;
    size_t hi = sizeof mw_keysym_ucs4_legacy / sizeof mw_keysym_ucs4_legacy[0];
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (ks < mw_keysym_ucs4_legacy[mid].ks) hi = mid;
        else if (ks > mw_keysym_ucs4_legacy[mid].ks) lo = mid + 1;
        else return mw_keysym_ucs4_legacy[mid].ucs;
    }
    return 0;
}

MW_EXPORT unsigned int KeySymToUcs4(KeySym keysym)
{
    unsigned long ks = (unsigned long)keysym;
    if ((ks & 0xff000000UL) == 0x01000000UL)
        return (unsigned int)(ks & 0xffffffUL);
    if (ks >= 0x01 && ks <= 0xff)
        return (unsigned int)ks;
    if (ks >= 0x100 && ks <= 0x20ac)
        return keysym_legacy_ucs4(ks);
    return 0;
 }

/* Allocates Xlib's XModifierKeymap struct and keycode matrix. */
XModifierKeymap *_Nullable XNewModifiermap(int max_keys_per_mod)
{
    if (max_keys_per_mod < 0) max_keys_per_mod = 0;
    /* XFreeModifiermap frees both the struct and the matrix. */
    size_t count = (size_t)max_keys_per_mod * 8;
    XModifierKeymap *__single m = ((XModifierKeymap *__single)(calloc(1, sizeof *m)));
    if (!m) return NULL;
    KeyCode *__single _Nullable mm = NULL;
    if (count) {
        mm = calloc(count, sizeof(KeyCode));
        if (!mm) { free(m); return NULL; }
    }
    m->max_keypermod = max_keys_per_mod;
    m->modifiermap = mm;
    return m;
 }

/* Mutates Xlib's raw contiguous XModifierKeymap block, growing/repacking the
 * trailing KeyCode matrix by modifier rows. */
XModifierKeymap *_Nullable XInsertModifiermapEntry(XModifierKeymap *_Nullable modmap,
                                                   KeyCode keycode_entry, int modifier)
{
    if (!modmap || modifier < 0 || modifier >= 8) return modmap;
    int per = modmap->max_keypermod;
    KeyCode *__bidi_indexable view = modmap_view(modmap);
    if (!view) return modmap;
    for (int i = 0; i < per; i++) {
        if (view[(size_t)modifier * (size_t)per + (size_t)i] == keycode_entry)
            return modmap;
    }
    for (int i = 0; i < per; i++) {
        size_t idx = (size_t)modifier * (size_t)per + (size_t)i;
        if (view[idx] == 0) {
            view[idx] = keycode_entry;
            return modmap;
        }
    }
    int new_per = per + 1;
    XModifierKeymap *_Nullable nm = XNewModifiermap(new_per);
    if (!nm || !nm->modifiermap) return NULL;
    KeyCode *__bidi_indexable nview = modmap_view(nm);
    if (!nview) return NULL;
    for (int m = 0; m < 8; m++) {
        if (per > 0) {
            for (int i = 0; i < per; i++)
                nview[(size_t)m * (size_t)new_per + (size_t)i] =
                    view[(size_t)m * (size_t)per + (size_t)i];
        }
    }
    nview[(size_t)modifier * (size_t)new_per + (size_t)per] = keycode_entry;
    XFreeModifiermap(modmap);
    return nm;
 }

/* Clears an entry in Xlib's raw contiguous XModifierKeymap row array. */
XModifierKeymap *_Nullable XDeleteModifiermapEntry(XModifierKeymap *_Nullable modmap,
                                                   KeyCode keycode_entry, int modifier)
{
    if (!modmap || modifier < 0 || modifier >= 8 || !modmap->modifiermap)
        return modmap;
    int per = modmap->max_keypermod;
    KeyCode *__bidi_indexable view = modmap_view(modmap);
    if (!view) return modmap;
    for (int i = 0; i < per; i++) {
        size_t idx = (size_t)modifier * (size_t)per + (size_t)i;
        if (view[idx] == keycode_entry) view[idx] = 0;
    }
    return modmap;
 }
