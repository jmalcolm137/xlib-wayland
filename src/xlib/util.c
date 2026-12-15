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

unsigned int mw_trace_flags(void)
{__unsafe { 
    if (atomic_load_explicit(&g_trace_inited, memory_order_acquire))
        return atomic_load_explicit(&g_trace_flags, memory_order_relaxed);
    unsigned int f = 0;
    if (mw_getenv("MW_TRACE"))        f |= MW_TF_TRACE;
    if (mw_getenv("MW_TRACE_RENDER")) f |= MW_TF_RENDER;
    if (mw_getenv("MW_TRACE_REGION")) f |= MW_TF_REGION;
    if (mw_getenv("MW_DND_TRACE"))    f |= MW_TF_DND;
    if (mw_secure_getenv("MW_DUMP"))         f |= MW_TF_DUMP;
    const char *__single gate = mw_cstr(mw_getenv("MW_RENDER"));
    if (gate && (((const char *__unsafe_indexable)(gate))[0] == '0' || ((const char *__unsafe_indexable)(gate))[0] == 'n' || ((const char *__unsafe_indexable)(gate))[0] == 'N'))
        f |= MW_TF_NO_RENDER;
    atomic_store_explicit(&g_trace_flags, f, memory_order_relaxed);
    atomic_store_explicit(&g_trace_inited, 1, memory_order_release);
    return f;
 }}

/* ------------------------------------------------------- monotonic clock */

uint64_t mw_now_ms(void)
{__unsafe { 
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
 }}

/* ------------------------------------------------------------- hex codec */

void mw_hex_encode(const unsigned char *in, size_t n, char *out)
{__unsafe { 
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        ((char *__unsafe_indexable)(out))[i * 2]     = ((const char *__unsafe_indexable)(hex))[((const unsigned char *__unsafe_indexable)(in))[i] >> 4];
        ((char *__unsafe_indexable)(out))[i * 2 + 1] = ((const char *__unsafe_indexable)(hex))[((const unsigned char *__unsafe_indexable)(in))[i] & 0xf];
    }
    ((char *__unsafe_indexable)(out))[n * 2] = 0;
 }}

static int hex_val(int c)
{__unsafe { 
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
 }}

size_t mw_hex_decode(const char *hex, unsigned char *out, size_t max_bytes)
{__unsafe { 
    size_t i = 0;
    if (!hex) return 0;
    while (i < max_bytes && ((const char *__unsafe_indexable)(hex))[0] && ((const char *__unsafe_indexable)(hex))[1]) {
        int hi = hex_val((unsigned char)((const char *__unsafe_indexable)(hex))[0]);
        int lo = hex_val((unsigned char)((const char *__unsafe_indexable)(hex))[1]);
        if (hi < 0 || lo < 0) break;
        ((unsigned char *__unsafe_indexable)(out))[i++] = (unsigned char)((hi << 4) | lo);
        (hex = ((const char *)mw_forge((( (const char *__unsafe_indexable)(hex)) + (2)))));
    }
    return i;
 }}

/* --------------------------------------------------------- array growth */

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
    void *__single nptr = ((void *__single)(realloc(*ptr, ncap * elem_size)));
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
    mw_memset(&ev, 0, sizeof ev);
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

void mw_wl_string(char *out, size_t n, const char *in, bool latin1)
{__unsafe { 
    size_t o = 0;
    if (!out || n == 0) return;
    const unsigned char *__single s = (const unsigned char *)mw_cstr(in ? in : "");
    size_t left = strlen((const char *)s);
    while (left) {
        size_t k;
        unsigned char tmp[4];
        const unsigned char *__single src = ((const unsigned char *__single)(s));
        if (latin1) {
            k = mw_utf8_put(tmp, ((const unsigned char *__unsafe_indexable)(s))[0]);
            src = tmp;
            ({ const unsigned char * __mw_old = (s); (s) = ((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(s)) + (1)))); __mw_old; }); left--;
        } else {
            k = mw_utf8_seq_len(s, left);
            if (k == 0) { ((unsigned char *__unsafe_indexable)(tmp))[0] = '?'; src = tmp; ({ const unsigned char * __mw_old = (s); (s) = ((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(s)) + (1)))); __mw_old; }); left--; k = 1; }
            else { (s = ((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(s)) + (k))))); left -= k; }
        }
        if (o + k >= n) break;              /* never split a sequence */
        mw_memcpy(((char *)mw_forge((( (char *__unsafe_indexable)(out)) + (o)))), src, k);
        o += k;
    }
    ((char *__unsafe_indexable)(out))[o] = 0;
 }}
