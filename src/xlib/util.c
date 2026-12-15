/* util.c — shared internal utilities (cached trace flags, monotonic clock,
 * hex codec, selection-notify helper). */
#include "internal.h"
#include <stdatomic.h>

#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---------------------------------------------------------- trace flags */

static _Atomic unsigned int g_trace_flags;
static _Atomic int g_trace_inited;

unsigned int mw_trace_flags(void)
{
    if (atomic_load_explicit(&g_trace_inited, memory_order_acquire))
        return atomic_load_explicit(&g_trace_flags, memory_order_relaxed);
    unsigned int f = 0;
    if (getenv("MW_TRACE"))        f |= MW_TF_TRACE;
    if (getenv("MW_TRACE_RENDER")) f |= MW_TF_RENDER;
    if (getenv("MW_TRACE_REGION")) f |= MW_TF_REGION;
    if (getenv("MW_DND_TRACE"))    f |= MW_TF_DND;
    if (mw_secure_getenv("MW_DUMP"))         f |= MW_TF_DUMP;
    const char *gate = getenv("MW_RENDER");
    if (gate && (gate[0] == '0' || gate[0] == 'n' || gate[0] == 'N'))
        f |= MW_TF_NO_RENDER;
    atomic_store_explicit(&g_trace_flags, f, memory_order_relaxed);
    atomic_store_explicit(&g_trace_inited, 1, memory_order_release);
    return f;
}

/* ------------------------------------------------------- monotonic clock */

uint64_t mw_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

/* ------------------------------------------------------------- hex codec */

void mw_hex_encode(const unsigned char *in, size_t n, char *out)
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

size_t mw_hex_decode(const char *hex, unsigned char *out, size_t max_bytes)
{
    size_t i = 0;
    if (!hex) return 0;
    while (i < max_bytes && hex[0] && hex[1]) {
        int hi = hex_val((unsigned char)hex[0]);
        int lo = hex_val((unsigned char)hex[1]);
        if (hi < 0 || lo < 0) break;
        out[i++] = (unsigned char)((hi << 4) | lo);
        hex += 2;
    }
    return i;
}

/* --------------------------------------------------------- array growth */

bool mw_grow(void **ptr, size_t *cap, size_t need, size_t elem_size)
{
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
}

/* ----------------------------------------------------- selection notify */

void mw_send_selection_notify(Display *d, Window requestor, Atom selection,
                              Atom target, Atom property, Time time)
{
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
}

/* ------------------------------------------------- Wayland string sanitiser */

void mw_wl_string(char *out, size_t n, const char *in, bool latin1)
{
    size_t o = 0;
    if (!out || n == 0) return;
    const unsigned char *s = (const unsigned char *)(in ? in : "");
    size_t left = strlen((const char *)s);
    while (left) {
        size_t k;
        unsigned char tmp[4];
        const unsigned char *src = s;
        if (latin1) {
            k = mw_utf8_put(tmp, s[0]);
            src = tmp;
            s++; left--;
        } else {
            k = mw_utf8_seq_len(s, left);
            if (k == 0) { tmp[0] = '?'; src = tmp; s++; left--; k = 1; }
            else { s += k; left -= k; }
        }
        if (o + k >= n) break;              /* never split a sequence */
        memcpy(out + o, src, k);
        o += k;
    }
    out[o] = 0;
}
