/* utf8.h — shared UTF-8 encode/decode helpers.
 *
 * Kept header-only (static inline) so libX11, the raster backend and sibling
 * extension libraries such as libXft can share one implementation without
 * widening the dynamic symbol table.
 */
#ifndef MW_UTF8_H
#define MW_UTF8_H

#include "mw_safe.h"

/* Encode Unicode code point `cp` as 1..4 UTF-8 bytes into `out`.
 * Out-of-range values and UTF-16 surrogates are replaced with U+FFFD. */
static inline size_t mw_utf8_put(unsigned char *out, uint32_t cp)
{
    if (cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) cp = 0xFFFDu;
    if (cp < 0x80u) {
        *MW_AT(unsigned char, out, 0) = (unsigned char)cp;
        return 1;
    }
    if (cp < 0x800u) {
        *MW_AT(unsigned char, out, 0) = (unsigned char)(0xC0u | (cp >> 6));
        *MW_AT(unsigned char, out, 1) = (unsigned char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp < 0x10000u) {
        *MW_AT(unsigned char, out, 0) = (unsigned char)(0xE0u | (cp >> 12));
        *MW_AT(unsigned char, out, 1) = (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu));
        *MW_AT(unsigned char, out, 2) = (unsigned char)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    *MW_AT(unsigned char, out, 0) = (unsigned char)(0xF0u | (cp >> 18));
    *MW_AT(unsigned char, out, 1) = (unsigned char)(0x80u | ((cp >> 12) & 0x3Fu));
    *MW_AT(unsigned char, out, 2) = (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu));
    *MW_AT(unsigned char, out, 3) = (unsigned char)(0x80u | (cp & 0x3Fu));
    return 4;
}

/* Length (1..4) of the valid UTF-8 sequence starting at `s` within `left`
 * bytes, or 0 if invalid/truncated/overlong/surrogate. */
static inline size_t mw_utf8_seq_len(const unsigned char *s, size_t left)
{
    if (!s || left == 0) return 0;
    unsigned char c = *MW_AT(const unsigned char, s, 0);
    size_t n;
    uint32_t cp;
    if (c < 0x80u) return 1;
    if (c >= 0xC2u && c <= 0xDFu) { n = 2; cp = c & 0x1Fu; }
    else if (c >= 0xE0u && c <= 0xEFu) { n = 3; cp = c & 0x0Fu; }
    else if (c >= 0xF0u && c <= 0xF4u) { n = 4; cp = c & 0x07u; }
    else return 0;
    if (n > left) return 0;
    for (size_t i = 1; i < n; i++) {
        unsigned char b = *MW_AT(const unsigned char, s, i);
        if ((b & 0xC0u) != 0x80u) return 0;
        cp = (cp << 6) | (b & 0x3Fu);
    }
    if ((n == 3 && (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu))) ||
        (n == 4 && (cp < 0x10000u || cp > 0x10FFFFu)))
        return 0;
    return n;
}

/* Decode the next UTF-8 code point from [*p, end), advancing *p.
 * Invalid bytes advance by 1 and return U+FFFD. */
static inline uint32_t mw_utf8_next(const unsigned char *_Unchecked *p,
                                    const unsigned char *end)
{
    const unsigned char *__single s =
        MW_FORGE_PTR(const unsigned char *, *p);
    if (s >= end) return 0;
    size_t left = (size_t)((uintptr_t)end - (uintptr_t)s);
    size_t n = mw_utf8_seq_len(s, left);
    if (n == 0) {
        *p = MW_FORGE_PTR(const unsigned char *, (uintptr_t)s + 1);
        return 0xFFFDu;
    }
    uint32_t cp;
    unsigned char b0 = *MW_AT(const unsigned char, s, 0);
    if (n == 1)      cp = b0;
    else if (n == 2) cp = ((uint32_t)(b0 & 0x1Fu) << 6) |
                          (uint32_t)(*MW_AT(const unsigned char, s, 1) & 0x3Fu);
    else if (n == 3) cp = ((uint32_t)(b0 & 0x0Fu) << 12) |
                          ((uint32_t)(*MW_AT(const unsigned char, s, 1) & 0x3Fu) << 6) |
                          (uint32_t)(*MW_AT(const unsigned char, s, 2) & 0x3Fu);
    else             cp = ((uint32_t)(b0 & 0x07u) << 18) |
                          ((uint32_t)(*MW_AT(const unsigned char, s, 1) & 0x3Fu) << 12) |
                          ((uint32_t)(*MW_AT(const unsigned char, s, 2) & 0x3Fu) << 6) |
                          (uint32_t)(*MW_AT(const unsigned char, s, 3) & 0x3Fu);
    *p = MW_FORGE_PTR(const unsigned char *, (uintptr_t)s + n);
    return cp;
}

#endif /* MW_UTF8_H */
