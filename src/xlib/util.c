/* util.c — shared internal utilities (cached trace flags, monotonic clock,
 * hex codec, selection-notify helper). */
#include "mw_safe.h"
#include "internal.h"
#include <stdatomic.h>

#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---------------------------------------------------------- trace flags */

static _Atomic unsigned int g_trace_flags;
static _Atomic int g_trace_inited;

static bool env_truthy(const char *name)
{
    const char *v = getenv(name);
    if (!v) return false;
    const char *__bidi_indexable s = __null_terminated_to_indexable(v);
    return s[0] != 0 && s[0] != '0' && s[0] != 'n' && s[0] != 'N';
}

unsigned int mw_trace_flags(void)
{
    if (atomic_load_explicit(&g_trace_inited, memory_order_acquire))
        return atomic_load_explicit(&g_trace_flags, memory_order_relaxed);
    unsigned int f = 0;
    if (env_truthy("MW_TRACE"))        f |= MW_TF_TRACE;
    if (env_truthy("MW_TRACE_RENDER")) f |= MW_TF_RENDER;
    if (env_truthy("MW_TRACE_REGION")) f |= MW_TF_REGION;
    if (env_truthy("MW_DND_TRACE"))    f |= MW_TF_DND;
    if (env_truthy("MW_DUMP"))         f |= MW_TF_DUMP;
    {
        const char *gate = getenv("MW_RENDER");
        if (gate) {
            const char *__bidi_indexable g = __null_terminated_to_indexable(gate);
            if (g[0] == '0' || g[0] == 'n' || g[0] == 'N')
                f |= MW_TF_NO_RENDER;
        }
    }
    atomic_store_explicit(&g_trace_flags, f, memory_order_relaxed);
    atomic_store_explicit(&g_trace_inited, 1, memory_order_release);
    return f;
}

/* Duplicates a C string and restores the NUL-terminated result contract. */
char *__null_terminated _Nullable mw_strdup_term(const char *_Nullable s)
{__unsafe {
    if (!s) return NULL;
    return __unsafe_forge_null_terminated(char *, strdup(s));
}}

/* ------------------------------------------------------- monotonic clock */

uint64_t mw_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

/* ------------------------------------------------------------- hex codec */

void mw_hex_encode(const unsigned char *__counted_by(n) in, size_t n,
                   char *__counted_by(n * 2 + 1) out)
{
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[i * 2]     = hex[in[i] >> 4];
        out[i * 2 + 1] = hex[in[i] & 0xf];
    }
    out[n * 2] = 0;
}

static int hex_val(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

size_t mw_hex_decode(const char *__null_terminated hex,
                     unsigned char *__counted_by(max_bytes) out,
                     size_t max_bytes)
{
    const char *__bidi_indexable s = __null_terminated_to_indexable(hex);
    size_t i = 0;
    size_t pos = 0;
    while (i < max_bytes && s[pos] && s[pos + 1]) {
        int hi = hex_val((unsigned char)s[pos]);
        int lo = hex_val((unsigned char)s[pos + 1]);
        if (hi < 0 || lo < 0) break;
        out[i++] = (unsigned char)((hi << 4) | lo);
        pos += 2;
    }
    return i;
}

/* --------------------------------------------------------- array growth */

/* Type-erased growth is a deliberate C utility boundary: every caller passes a
 * typed array and keeps the size arithmetic.  Safe C's typed ownership model
 * cannot express a generic realloc of a void ** slot without an escape. */
bool mw_grow(void *_Unchecked *ptr, size_t *cap, size_t need, size_t elem_size)
{__unsafe {
    if (need <= *cap) return true;
    if (elem_size == 0) return false;
    size_t ncap = *cap ? *cap : 16;
    while (ncap < need) {
        if (ncap > SIZE_MAX / 2) { ncap = need; break; }
        ncap *= 2;
    }
    if (ncap > SIZE_MAX / elem_size) return false;
    void *nptr = realloc(*ptr, ncap * elem_size);
    if (!nptr) return false;
    *ptr = nptr;
    *cap = ncap;
    return true;
}}

/* ----------------------------------------------------- selection notify */

void mw_send_selection_notify(Display *d, Window requestor, Atom selection,
                              Atom target, Atom property, Time time)
{__unsafe {
    XEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.xselection.type = SelectionNotify;
    ev.xselection.display = d;
    ev.xselection.requestor = requestor;
    ev.xselection.selection = selection;
    ev.xselection.target = target;
    ev.xselection.property = property;
    ev.xselection.time = time;
    mw_put_event(d, &ev);
}}

/* ------------------------------------------------- Wayland string sanitiser */

void mw_wl_string(char *__counted_by(n) out, size_t n,
                  const char *_Nullable in _Noescape, bool latin1)
{
    if (n == 0) return;
    if (!in) { out[0] = 0; return; }
    const char *__bidi_indexable is = __null_terminated_to_indexable(in);
    const unsigned char *__bidi_indexable s =
        (const unsigned char *__bidi_indexable)is;
    size_t left = strlen(in);
    size_t o = 0;
    while (left) {
        size_t k;
        unsigned char tmp[4];
        const unsigned char *__bidi_indexable src = s;
        if (latin1) {
            k = mw_utf8_put(tmp, s[0]);
            src = tmp;
            s++;
            left--;
        } else {
            k = mw_utf8_seq_len(s, left);
            if (k == 0) {
                tmp[0] = '?';
                src = tmp;
                s++;
                left--;
                k = 1;
            } else {
                s += k;
                left -= k;
            }
        }
        if (o + k >= n) break;              /* never split a sequence */
        memcpy(out + o, src, k);
        o += k;
    }
    out[o] = 0;
}
