/* resource.c — Xlib resource manager (Xrm) for the Motif/Wayland Xlib.
 *
 * This is a self-contained implementation of the public Xrm API declared in
 * <X11/Xresource.h>.  It is intentionally independent of internal.h so that it
 * builds (and links into libX11) without the Wayland/XKB/pixman dependencies.
 *
 * Representation
 * --------------
 * Quarks are interned in a process-global string table.  A resource database
 * (XrmDatabase, i.e. struct _XrmHashBucketRec) is a flat list of complete
 * resource entries.  Each entry carries its own name/class quark list, its
 * tight/loose binding list, a representation type and a copied value.
 *
 * Lookup evaluates every entry against the query name/class lists with full
 * wildcard semantics (tight '.', loose '*', '?'/XrmQANY and class fallback) and
 * picks the entry whose match is "most specific" under the classic Xrm
 * precedence rules.  See the report accompanying this file for the exact
 * behaviours implemented versus approximated.
 *
 * Standard headers only, plus Xlib.h / Xresource.h:
 *     gcc -c -std=gnu11 -Wall -Wextra -I/usr/include resource.c
 */

#include "mw_safe.h"
#include "internal.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

#pragma GCC visibility push(default)
#include <X11/Xlib.h>
#include <X11/Xresource.h>
#pragma GCC visibility pop

/* Raw quark-array accessor used by checked resource paths after their own
 * bounds checks. */
#define RES_AT(type, base, i) \
    ({ type *__single __r; \
       __unsafe { __r = __unsafe_forge_single(type *, &((type *__unsafe_indexable)(base))[(i)]); } \
       __r; })

/* ================================================================== quarks */

typedef struct QuarkNode {
    struct QuarkNode *_Unchecked _Nullable next;
    unsigned long     hash;
    XrmQuark          quark;
    char             *__null_terminated _Nullable name;
} QuarkNode;

#define QUARK_BUCKETS 1024

static pthread_mutex_t quark_lock = PTHREAD_MUTEX_INITIALIZER;
static QuarkNode *quark_buckets[QUARK_BUCKETS];
static char     **_Nullable quark_names = NULL;
static int        quark_count = 0;
static int        quark_cap = 0;
static XrmQuark   next_unique = -1;

/* Cached well-known quarks ("String" and "?"). */
static XrmQuark quark_String = NULLQUARK;
static XrmQuark quark_ANY = NULLQUARK;

/* Hashes a legacy C string by byte scan over its plain pointer. */
static unsigned long
hash_string(const char *__null_terminated s)
{
    /* FNV-1a */
    const char *__bidi_indexable si = __null_terminated_to_indexable(s);
    unsigned long h = 1469598103934665603UL;
    for (size_t i = 0; si[i]; i++) {
        h ^= (unsigned char)si[i];
        h *= 1099511628211UL;
    }
    return h;
 }
/* Grows the process-global quark-name table with realloc. */
static Bool
grow_quarks(int need)
{
    int ncap = quark_cap ? quark_cap : 64;
    while (ncap <= need)
        ncap *= 2;
    char **__single nn = calloc((size_t)ncap, sizeof(char *));
    if (!nn)
        return False;
    if (quark_names) {
        for (int i = 0; i < quark_cap; i++)
            *RES_AT(char *, nn, i) = *RES_AT(char *, quark_names, i);
        free(quark_names);
    }
    quark_names = nn;
    quark_cap = ncap;
    return True;
 }

/* Interns into the locked global quark table; raw bucket/node/name-pointer
 * mutation stays together at this allocation boundary. */
static XrmQuark
intern(const char *__null_terminated s)
{
    if (!s)
        return NULLQUARK;
    unsigned long h = hash_string(s);
    pthread_mutex_lock(&quark_lock);
    for (QuarkNode *__single n = *RES_AT(QuarkNode *, quark_buckets,
                                           h % QUARK_BUCKETS);
         n; n = MW_FORGE_PTR(QuarkNode *, n->next))
        if (n->hash == h && n->name && strcmp(n->name, s) == 0) {
            XrmQuark q = n->quark;
            pthread_mutex_unlock(&quark_lock);
            return q;
        }

    XrmQuark q = (XrmQuark)(quark_count + 1);
    if (q >= quark_cap && !grow_quarks((int)q)) {
        pthread_mutex_unlock(&quark_lock);
        return NULLQUARK;
    }

    const char *__bidi_indexable si = __null_terminated_to_indexable(s);
    size_t len = 0;
    while (si[len]) len++;
    char *__single _Nullable copy = malloc(len + 1);
    if (!copy) {
        pthread_mutex_unlock(&quark_lock);
        return NULLQUARK;
    }
    for (size_t i = 0; i <= len; i++)
        *MW_AT(char, copy, i) = si[i];

    QuarkNode *__single _Nullable node = malloc(sizeof *node);
    if (!node) {
        free(copy);
        pthread_mutex_unlock(&quark_lock);
        return NULLQUARK;
    }
    node->hash = h;
    node->quark = q;
    node->name = MW_FORGE_PTR(char *__null_terminated, copy);
    node->next = *RES_AT(QuarkNode *, quark_buckets, h % QUARK_BUCKETS);
    *RES_AT(QuarkNode *, quark_buckets, h % QUARK_BUCKETS) = node;
    if (quark_names)
        *RES_AT(char *, quark_names, (int)q) = copy;
    quark_count = (int)q;
    pthread_mutex_unlock(&quark_lock);
    return q;
}

static pthread_once_t xrm_once = PTHREAD_ONCE_INIT;

static void
xrm_init_body(void)
{
    quark_String = intern("String");
    quark_ANY = intern("?");
 }

static void
xrm_init_once(void)
{
    pthread_once(&xrm_once, xrm_init_body);
 }

void
XrmInitialize(void)
{
    xrm_init_once();
 }

XrmQuark
XrmStringToQuark(_Xconst char *__null_terminated name)
{
    return intern(name);
 }

XrmQuark
XrmPermStringToQuark(_Xconst char *__null_terminated name)
{
    /* We always copy; the permanence contract only guarantees the caller's
     * string outlives the quark, which copying trivially satisfies. */
    return intern(name);
 }

XrmQuark
XrmUniqueQuark(void)
{
    pthread_mutex_lock(&quark_lock);
    XrmQuark q = next_unique;
    next_unique--;
    if (next_unique == 0)      /* never hand out NULLQUARK */
        next_unique = -1;
    pthread_mutex_unlock(&quark_lock);
    return q;
 }

/* Looks up a quark string in the process-global table; the raw table read
 * and legacy nonnull return contract stay at this audited boundary. */
XrmString
XrmQuarkToString(XrmQuark quark)
{__unsafe {
    pthread_mutex_lock(&quark_lock);
    XrmString res;
    if (quark <= 0 || (int)quark > quark_count) res = NULL;
    else res = __unsafe_forge_single(char *, ((char **__unsafe_indexable)(quark_names))[quark]);
    pthread_mutex_unlock(&quark_lock);
    return res;
 }}

/* Scans a NULLQUARK-terminated quark list. */
static int
quark_list_len(XrmQuarkList q)
{
    int n = 0;
    if (q)
        while (*RES_AT(const XrmQuark, q, n) != NULLQUARK)
            n++;
    return n;
 }

/* =========================================== string -> quark list parsing */

/* Tokenizes a C string into the caller quark array. */
void
XrmStringToQuarkList(_Xconst char *__null_terminated _Nullable name,
                     XrmQuarkList quarks)
{
    if (!quarks)
        return;
    if (!name) {
        *RES_AT(XrmQuark, quarks, 0) = NULLQUARK;
        return;
    }

    const char *__bidi_indexable s = __null_terminated_to_indexable(name);
    int have = 0;
    size_t start = 0;
    for (size_t i = 0;; i++) {
        char c = s[i];
        if (c == '.' || c == '*' || c == '\0') {
            if (i > start) {
                size_t len = i - start;
                char *__null_terminated _Nullable tmp = strndup(&s[start], len);
                if (tmp) {
                    *RES_AT(XrmQuark, quarks, have++) = intern(tmp);
                    free(tmp);
                } else {
                    *RES_AT(XrmQuark, quarks, have++) = NULLQUARK;
                }
            }
            if (c == '\0')
                break;
            start = i + 1;
        }
    }
    *RES_AT(XrmQuark, quarks, have) = NULLQUARK;
 }

/* Tokenizes a C string into caller binding/quark arrays. */
void
XrmStringToBindingQuarkList(_Xconst char *__null_terminated _Nullable name,
                            XrmBindingList bindings, XrmQuarkList quarks)
{
    if (!quarks)
        return;
    if (!bindings) {
        XrmStringToQuarkList(name, quarks);
        return;
    }
    if (!name) {
        *RES_AT(XrmQuark, quarks, 0) = NULLQUARK;
        return;
    }

    const char *__bidi_indexable s = __null_terminated_to_indexable(name);
    XrmBinding binding = XrmBindTightly;
    int have = 0;
    size_t start = 0;
    for (size_t i = 0;; i++) {
        char c = s[i];
        if (c == '.' || c == '*' || c == '\0') {
            if (i > start) {
                size_t len = i - start;
                char *__null_terminated _Nullable tmp = strndup(&s[start], len);
                *RES_AT(XrmBinding, bindings, have) = binding;
                if (tmp) {
                    *RES_AT(XrmQuark, quarks, have) = intern(tmp);
                    free(tmp);
                } else {
                    *RES_AT(XrmQuark, quarks, have) = NULLQUARK;
                }
                have++;
                binding = XrmBindTightly;
            }
            if (c == '\0')
                break;
            start = i + 1;
            if (c == '*')
                binding = XrmBindLoosely;
        }
    }
    *RES_AT(XrmQuark, quarks, have) = NULLQUARK;
 }

/* ============================================================== database */

typedef struct RmEntry {
    struct RmEntry *_Unchecked _Nullable next;
    int             n;          /* number of components */
    XrmBinding     *_Unchecked _Nullable bindings;   /* [n] */
    XrmQuark       *_Unchecked _Nullable quarks;     /* [n] */
    XrmRepresentation type;
    unsigned int    size;       /* value byte count (String values include NUL) */
    char           *_Unchecked _Nullable value;
} RmEntry;

struct _XrmHashBucketRec {
    RmEntry          *_Unchecked _Nullable entries;
    RmEntry          *_Unchecked _Nullable tail;
};

static XrmDatabase _Nullable
new_database(void)
{
    return calloc(1, sizeof(struct _XrmHashBucketRec));
 }

static void
free_entry(RmEntry *e)
{
    if (!e)
        return;
    free(e->bindings);
    free(e->quarks);
    free(e->value);
    free(e);
 }

static void
destroy_database(XrmDatabase _Nullable db)
{
    if (!db)
        return;
    RmEntry *__single e = ((RmEntry *__single)(db->entries));
    while (e) {
        RmEntry *__single next = ((RmEntry *__single)(e->next));
        free_entry(e);
        e = next;
    }
    free(db);
 }

/* Compares entry quark/binding arrays. */
static Bool
entry_key_equal(const RmEntry *e, XrmBindingList _Nullable bindings,
                XrmQuarkList _Nullable quarks)
{
    int i;
    if (!quarks || !e->quarks || !e->bindings) return False;
    for (i = 0; i < e->n; i++)
        if (*RES_AT(const XrmQuark, e->quarks, i) !=
            *RES_AT(const XrmQuark, quarks, i))
            return False;
    for (i = 0; i < e->n; i++) {
        XrmBinding b = bindings ? *RES_AT(const XrmBinding, bindings, i)
                                : XrmBindTightly;
        if (*RES_AT(const XrmBinding, e->bindings, i) != b)
            return False;
    }
    return True;
 }

/* Allocates/copies entry quark, binding and value buffers. */
static void
put_entry(XrmDatabase db, XrmBindingList bindings, XrmQuarkList quarks,
          XrmRepresentation type, XrmValue *value)
{
    int n;
    RmEntry *__single e;
    unsigned int sz;

    if (!db || !quarks || *RES_AT(const XrmQuark, quarks, 0) == NULLQUARK)
        return;
    n = quark_list_len(quarks);
    if (n <= 0)
        return;

    for (e = db->entries; e; e = e->next) {
        if (e->n == n && entry_key_equal(e, bindings, quarks)) {
            free(e->value);
            e->value = NULL;
            e->size = 0;
            char *__single copy = NULL;
            sz = value ? value->size : 0;
            if (sz && value && value->addr) {
                copy = malloc((size_t)sz + 1);
                if (!copy)
                    return;
                for (unsigned int i = 0; i < sz; i++)
                    *RES_AT(char, copy, i) = *RES_AT(const char, value->addr, i);
                *RES_AT(char, copy, sz) = '\0';
            }
            e->type = type;
            e->size = sz;
            e->value = copy;
            return;
        }
    }

    e = calloc(1, sizeof(*e));
    if (!e)
        return;
    e->n = n;
    e->bindings = malloc((size_t)n * sizeof(XrmBinding));
    e->quarks = malloc((size_t)n * sizeof(XrmQuark));
    if (!e->bindings || !e->quarks) {
        free_entry(e);
        return;
    }
    for (int i = 0; i < n; i++) {
        *RES_AT(XrmBinding, e->bindings, i) =
            bindings ? *RES_AT(const XrmBinding, bindings, i) : XrmBindTightly;
        *RES_AT(XrmQuark, e->quarks, i) = *RES_AT(const XrmQuark, quarks, i);
    }

    sz = value ? value->size : 0;
    if (sz && value && value->addr) {
        e->value = malloc((size_t)sz + 1);
        if (!e->value) {
            free_entry(e);
            return;
        }
        for (unsigned int i = 0; i < sz; i++)
            *RES_AT(char, e->value, i) = *RES_AT(const char, value->addr, i);
        *RES_AT(char, e->value, sz) = '\0';
    }
    e->type = type;
    e->size = sz;

    if (db->tail)
        db->tail->next = e;
    else
        db->entries = e;
    db->tail = e;
 }

/* =============================================================== matching */

/*
 * Match ranks, evaluated at a single query position.  Lower is better; this
 * encodes the classic Xrm preference order (name before class before '?',
 * tight before loose) and the fact that matching an earlier query position
 * always beats skipping it.
 */
#define RANK_SKIP 6

static int
match_rank(XrmQuark v, XrmQuark name, XrmQuark cls, Bool tight)
{
    if (v == name)
        return tight ? 0 : 1;
    if (v == cls)
        return tight ? 2 : 3;
    if (v == quark_ANY)
        return tight ? 4 : 5;
    return -1;
 }

/*
 * Depth-first match of one entry against a complete query.  Choices are
 * explored earliest-position-first, so the first successful alignment found is
 * also the lexicographically most specific one for this entry.
 */
/* Recursive wildcard matcher over entry/query quark lists. */
static Bool
match_rec(const RmEntry *e, int ei, int qi, XrmQuarkList names,
          XrmQuarkList classes, int m, int *ranks)
{
    XrmQuark v;
    if (!e->quarks || !e->bindings || !names || !classes || !ranks)
        return False;
    if (ei == e->n)
        return qi == m;
    if (qi > m)
        return False;

    v = *RES_AT(const XrmQuark, e->quarks, ei);
    if (*RES_AT(const XrmBinding, e->bindings, ei) == XrmBindTightly) {
        int r;
        int old;
        if (qi >= m)
            return False;
        r = match_rank(v, *RES_AT(const XrmQuark, names, qi),
                       *RES_AT(const XrmQuark, classes, qi), True);
        if (r < 0)
            return False;
        old = *RES_AT(int, ranks, qi);
        *RES_AT(int, ranks, qi) = r;
        if (match_rec(e, ei + 1, qi + 1, names, classes, m, ranks))
            return True;
        *RES_AT(int, ranks, qi) = old;
        return False;
    } else {
        int j;
        for (j = qi; j < m; j++) {
            int r = match_rank(v, *RES_AT(const XrmQuark, names, j),
                               *RES_AT(const XrmQuark, classes, j), False);
            int old;
            if (r < 0)
                continue;
            old = *RES_AT(int, ranks, j);
            *RES_AT(int, ranks, j) = r;
            if (match_rec(e, ei + 1, j + 1, names, classes, m, ranks))
                return True;
            *RES_AT(int, ranks, j) = old;
        }
        return False;
    }
 }

static int
cmp_ranks(const int *__counted_by(n) a, const int *__counted_by(n) b, int n)
{
    for (int i = 0; i < n; i++)
        if (a[i] != b[i])
            return a[i] - b[i];
    return 0;
 }

/* Evaluates all entries against query/rank arrays. */
static RmEntry *_Nullable
best_match(XrmDatabase db, XrmQuarkList names, XrmQuarkList classes, int m)
{
    RmEntry *__single _Nullable best = NULL;
    int stack_ranks[32], stack_best[32];
    int *__single ranks = stack_ranks;
    int *__single best_ranks = stack_best;
    if (m > 32) {
        ranks = malloc((size_t)m * sizeof(int));
        best_ranks = malloc((size_t)m * sizeof(int));
    }
    RmEntry *__single e;

    xrm_init_once();
    if (!db || m <= 0 || !names || !ranks || !best_ranks) {
        if (ranks != stack_ranks) free(ranks);
        if (best_ranks != stack_best) free(best_ranks);
        return NULL;
    }

    XrmQuark last_n = *RES_AT(const XrmQuark, names, m - 1);
    XrmQuark last_c = classes ? *RES_AT(const XrmQuark, classes, m - 1)
                              : NULLQUARK;

    for (e = db->entries; e; e = e->next) {
        int i;
        if (e->n < 1 || !e->quarks)
            continue;
        /* Fast reject on the leaf quark: in Xrm the final component of a rule
         * must match the final component of the query (name, class, or '?'). */
        XrmQuark eq = *RES_AT(const XrmQuark, e->quarks, e->n - 1);
        if (eq != last_n && eq != last_c && eq != quark_ANY)
            continue;
        for (i = 0; i < m; i++)
            *RES_AT(int, ranks, i) = RANK_SKIP;
        if (!match_rec(e, 0, 0, names, classes, m, ranks))
            continue;
        if (!best || cmp_ranks(ranks, best_ranks, m) < 0) {
            best = e;
            for (i = 0; i < m; i++)
                *RES_AT(int, best_ranks, i) = *RES_AT(int, ranks, i);
        }
    }

    if (ranks != stack_ranks) free(ranks);
    if (best_ranks != stack_best) free(best_ranks);
    return best;
 }

/* ========================================================== put interface */

void
XrmQPutResource(XrmDatabase _Nullable *pdb, XrmBindingList bindings,
                XrmQuarkList quarks, XrmRepresentation type, XrmValue *value)
{
    if (!pdb)
        return;
    if (!*pdb) {
        *pdb = new_database();
        if (!*pdb)
            return;
    }
    put_entry(*pdb, bindings, quarks, type, value);
 }

void
XrmPutResource(XrmDatabase _Nullable *pdb, _Xconst char *__null_terminated specifier,
               _Xconst char *__null_terminated type, XrmValue *value)
{
    size_t cap;
    XrmBinding *__single bindings;
    XrmQuark *__single quarks;

    if (!pdb || !specifier)
        return;
    cap = strlen(specifier) + 2;
    bindings = (XrmBinding *)malloc(cap * sizeof(XrmBinding));
    quarks = (XrmQuark *)malloc(cap * sizeof(XrmQuark));
    if (!bindings || !quarks) {
        free(bindings);
        free(quarks);
        return;
    }
    XrmStringToBindingQuarkList(specifier, bindings, quarks);
    XrmQPutResource(pdb, bindings, quarks, XrmStringToQuark(type), value);
    free(bindings);
    free(quarks);
 }

void
XrmQPutStringResource(XrmDatabase _Nullable *pdb, XrmBindingList bindings,
                      XrmQuarkList quarks, _Xconst char *__null_terminated str)
{
    XrmValue value;

    xrm_init_once();
    value.addr = (XPointer)mw_cstr(str);
    value.size = (unsigned int)(strlen(str) + 1);
    XrmQPutResource(pdb, bindings, quarks, quark_String, &value);
 }

void
XrmPutStringResource(XrmDatabase _Nullable *pdb, _Xconst char *__null_terminated specifier,
                     _Xconst char *__null_terminated str)
{
    size_t cap;
    XrmBinding *__single bindings;
    XrmQuark *__single quarks;

    if (!pdb || !specifier || !str)
        return;
    cap = strlen(specifier) + 2;
    bindings = (XrmBinding *)malloc(cap * sizeof(XrmBinding));
    quarks = (XrmQuark *)malloc(cap * sizeof(XrmQuark));
    if (!bindings || !quarks) {
        free(bindings);
        free(quarks);
        return;
    }
    XrmStringToBindingQuarkList(specifier, bindings, quarks);
    XrmQPutStringResource(pdb, bindings, quarks, str);
    free(bindings);
    free(quarks);
 }

/* ======================================================= database parsing */

/* Read one logical line, honouring backslash-newline continuations and
 * stripping the leading whitespace of a continuation.  Returns a malloc'd
 * NUL-terminated string and advances *pp past the consumed input. */
/* Parses continuation/escape lines with raw input-pointer advancement and a
 * growable malloc byte buffer. */
static char *__null_terminated _Nullable
read_logical_line(const char *__null_terminated *pp)
{
    const char *__bidi_indexable p = __null_terminated_to_indexable(*pp);
    size_t cap = 128, len = 0, i = 0;
    char *__single _Nullable b = malloc(cap);
    if (!b) {
        *pp = MW_FORGE_PTR(const char *__null_terminated, (uintptr_t)*pp + i);
        return NULL;
    }
    for (;;) {
        unsigned char c = (unsigned char)p[i];
        if (c == '\0') break;
        if (c == '\n') { i++; break; }
        if (c == '\r') { i++; continue; }
        if (c == '\\') {
            if (p[i + 1] == '\n') {
                i += 2;
                while (p[i] == ' ' || p[i] == '\t') i++;
                continue;
            }
            if (p[i + 1] == '\r' && p[i + 2] == '\n') {
                i += 3;
                while (p[i] == ' ' || p[i] == '\t') i++;
                continue;
            }
        }
        if (len + 2 > cap) {
            size_t ncap = cap * 2;
            char *__single nb = realloc(b, ncap);
            if (!nb) {
                free(b);
                *pp = MW_FORGE_PTR(const char *__null_terminated, (uintptr_t)*pp + i);
                return NULL;
            }
            b = nb;
            cap = ncap;
        }
        *MW_AT(char, b, len++) = (char)c;
        i++;
    }
    *MW_AT(char, b, len) = '\0';
    *pp = MW_FORGE_PTR(const char *__null_terminated, (uintptr_t)*pp + i);
    return MW_FORGE_PTR(char *__null_terminated, b);
}

/* Process backslash escapes in a value in place; returns the same pointer. */
/* Escape expansion with in-place raw read/write character pointers. */
static char *
unescape_inplace(char *__null_terminated s)
{
    char *__bidi_indexable p = __null_terminated_to_indexable(s);
    size_t r = 0, w = 0;
    while (p[r]) {
        if (p[r] == '\\') {
            r++;
            if (p[r] == 'n') {
                p[w++] = '\n';
                r++;
            } else if (p[r] == '\\') {
                p[w++] = '\\';
                r++;
            } else if (p[r] >= '0' && p[r] <= '7') {
                int v = 0, k = 0;
                while (k < 3 && p[r] >= '0' && p[r] <= '7') {
                    v = v * 8 + (p[r] - '0');
                    r++;
                    k++;
                }
                p[w++] = (char)v;
            } else if (p[r] == '\0') {
                break;
            } else {
                p[w++] = p[r++];
            }
        } else {
            p[w++] = p[r++];
        }
    }
    p[w] = '\0';
    return MW_FORGE_PTR(char *, s);
}

/* Destructive resource-line tokenizer using checked in-place trimming. */
static void
parse_one_line(XrmDatabase db, char *__null_terminated line)
{
    char *__bidi_indexable p = __null_terminated_to_indexable(line);
    XrmRepresentation type = NULLQUARK;
    XrmValue value;

    size_t colon = 0;
    while (p[colon] && p[colon] != ':') colon++;
    if (!p[colon]) return;
    p[colon] = '\0';

    size_t lstart = 0;
    while (p[lstart] == ' ' || p[lstart] == '\t') lstart++;
    size_t lend = colon;
    while (lend > lstart && (p[lend - 1] == ' ' || p[lend - 1] == '\t'))
        lend--;
    p[lend] = '\0';
    if (!p[lstart]) return;

    xrm_init_once();
    type = quark_String;

    size_t eq = lstart;
    while (p[eq] && p[eq] != '=') eq++;
    if (p[eq] == '=') {
        p[eq] = '\0';
        size_t tstart = eq + 1;
        while (p[tstart] == ' ' || p[tstart] == '\t') tstart++;
        size_t tend = tstart;
        while (p[tend]) tend++;
        while (tend > tstart && (p[tend - 1] == ' ' || p[tend - 1] == '\t'))
            tend--;
        p[tend] = '\0';
        if (p[tstart])
            type = XrmStringToQuark(MW_FORGE_PTR(const char *__null_terminated,
                                                (uintptr_t)line + tstart));
        lend = eq;
        while (lend > lstart && (p[lend - 1] == ' ' || p[lend - 1] == '\t'))
            lend--;
        p[lend] = '\0';
    }

    size_t rstart = colon + 1;
    while (p[rstart] == ' ' || p[rstart] == '\t') rstart++;
    char *__null_terminated rhs_term =
        MW_FORGE_PTR(char *__null_terminated, (uintptr_t)line + rstart);
    char *rhs = unescape_inplace(rhs_term);
    (void)rhs;
    size_t rlen = 0;
    while (p[rstart + rlen]) rlen++;

    size_t cap = (lend - lstart) + 2;
    XrmBinding *__single _Nullable bindings = malloc(cap * sizeof(XrmBinding));
    XrmQuark *__single _Nullable quarks = malloc(cap * sizeof(XrmQuark));
    if (!bindings || !quarks) {
        free(bindings);
        free(quarks);
        return;
    }
    const char *__null_terminated lhs =
        MW_FORGE_PTR(const char *__null_terminated, (uintptr_t)line + lstart);
    XrmStringToBindingQuarkList(lhs, bindings, quarks);

    value.addr = MW_FORGE_PTR(XPointer, (uintptr_t)line + rstart);
    value.size = (unsigned int)(rlen + 1);
    put_entry(db, bindings, quarks, type, &value);

    free(bindings);
    free(quarks);
}

static char *__null_terminated _Nullable read_in_file(const char *filename);

/* `#include "file"`: a relative name is taken from the including file's
 * directory (the current directory for a string database), as in libX11. */
static void parse_database_in(XrmDatabase db, const char *data, Bool doall,
                              const char *__null_terminated _Nullable dir,
                              int depth, int *includes);

/* Depth alone does not bound the work: a file that includes itself twice
 * doubles at every level.  Cap the total number of includes per parse. */
#define XRM_MAX_INCLUDES 256
#define XRM_MAX_FILE     (16L << 20)

/* Resolves #include path strings and reads included files. */
static void include_file(XrmDatabase db, const char *__null_terminated line,
                         const char *__null_terminated _Nullable dir,
                         int depth, int *includes)
{
    const char *__bidi_indexable lp = __null_terminated_to_indexable(line);
    size_t q = 0;
    while (lp[q] && lp[q] != '"') q++;
    if (!lp[q]) return;
    size_t e = q + 1;
    while (lp[e] && lp[e] != '"') e++;
    if (!lp[e] || e == q + 1 || depth >= 100 ||
        ++*includes > XRM_MAX_INCLUDES)
        return;
    size_t nlen = e - q - 1;
    size_t dlen = (lp[q + 1] != '/' && dir) ? strlen(dir) : 0;
    char *__single _Nullable path = malloc(dlen + 1 + nlen + 1);
    if (!path) return;
    if (dlen) {
        const char *__bidi_indexable dp = __null_terminated_to_indexable(dir);
        for (size_t i = 0; i < dlen; i++)
            *MW_AT(char, path, i) = dp[i];
        *MW_AT(char, path, dlen) = '/';
        for (size_t i = 0; i < nlen; i++)
            *MW_AT(char, path, dlen + 1 + i) = lp[q + 1 + i];
        *MW_AT(char, path, dlen + 1 + nlen) = 0;
    } else {
        for (size_t i = 0; i < nlen; i++)
            *MW_AT(char, path, i) = lp[q + 1 + i];
        *MW_AT(char, path, nlen) = 0;
    }
    char *__null_terminated _Nullable text =
        read_in_file(MW_FORGE_PTR(const char *__null_terminated, path));
    if (text) {
        size_t slash = 0;
        bool have_slash = false;
        size_t plen = dlen + (dlen ? 1 : 0) + nlen;
        for (size_t i = 0; i < plen; i++)
            if (*MW_AT(const char, path, i) == '/') { slash = i; have_slash = true; }
        if (have_slash) *MW_AT(char, path, slash) = 0;
        parse_database_in(db, text, True,
                          have_slash ? MW_FORGE_PTR(const char *__null_terminated, path)
                                     : NULL,
                          depth + 1, includes);
        free(text);
    }
    free(path);
}

/* Wrapper around the audited database text parser. */
static void
parse_database(XrmDatabase db, const char *__null_terminated data, Bool doall)
{
    parse_database_in(db, data, doall, NULL, 0, NULL);
 }

/* Scans resource-database text with bounded directive and logical-line parsing. */
static void
parse_database_in(XrmDatabase db, const char *__null_terminated data, Bool doall,
                  const char *__null_terminated _Nullable dir,
                  int depth, int *includes)
{
    int local_includes = 0;
    if (!db || !data)
        return;
    if (!includes)
        includes = &local_includes;

    const char *__null_terminated cur = data;
    for (;;) {
        const char *__bidi_indexable p = __null_terminated_to_indexable(cur);
        size_t pos = 0;
        while (p[pos] == ' ' || p[pos] == '\t' || p[pos] == '\n' || p[pos] == '\r')
            pos++;
        if (!p[pos])
            break;
        if (p[pos] == '!') {          /* comment */
            while (p[pos] && p[pos] != '\n')
                pos++;
            cur = MW_FORGE_PTR(const char *__null_terminated, (uintptr_t)cur + pos);
            continue;
        }
        if (p[pos] == '#') {          /* directive: only #include is known */
            size_t start = pos;
            while (p[pos] && p[pos] != '\n')
                pos++;
            size_t end = pos;
            size_t k = start + 1;
            while (p[k] == ' ' || p[k] == '\t') k++;
            static const char include_kw[] = "include";
            bool is_include = true;
            for (size_t j = 0; j < 7; j++)
                if (p[k + j] != include_kw[j]) { is_include = false; break; }
            if (is_include) {
                size_t l = end - start;
                char *__single _Nullable line = malloc(l + 1);
                if (line) {
                    for (size_t j = 0; j < l; j++)
                        *MW_AT(char, line, j) = p[start + j];
                    *MW_AT(char, line, l) = 0;
                    include_file(db,
                                 MW_FORGE_PTR(const char *__null_terminated, line),
                                 dir, depth, includes);
                    free(line);
                }
            }
            cur = MW_FORGE_PTR(const char *__null_terminated, (uintptr_t)cur + pos);
            continue;
        }
        cur = MW_FORGE_PTR(const char *__null_terminated, (uintptr_t)cur + pos);
        {
            char *__null_terminated _Nullable line = read_logical_line(&cur);
            if (!line)
                break;
            parse_one_line(db, line);
            free(line);
        }
        if (!doall)
            break;
    }
}

XrmDatabase
XrmGetStringDatabase(const char *__null_terminated data)
{
    XrmDatabase db;

    xrm_init_once();
    db = new_database();
    if (!db)
        return NULL;
    parse_database(db, data, True);
    return db;
 }

/* Opens a bounded regular file and fills a malloc NUL-terminated byte buffer
 * with raw read() offsets; audited file I/O boundary. */
static char *__null_terminated _Nullable
read_in_file(const char *filename)
{
    struct stat st;
    size_t rd = 0;
    int fd;

    if (!filename)
        return NULL;
    /* O_NONBLOCK so a FIFO named in an #include cannot hang the open; only
     * regular files of sane size are read. */
    fd = open(filename, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0)
        return NULL;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        st.st_size > XRM_MAX_FILE) {
        close(fd);
        return NULL;
    }
    size_t size = (size_t)st.st_size;
    char *__bidi_indexable buf = malloc(size + 1);
    if (!buf) {
        close(fd);
        return NULL;
    }
    while (rd < size) {
        ssize_t r = read(fd, &buf[rd], size - rd);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            break;
        rd += (size_t)r;
    }
    close(fd);
    buf[rd] = 0;
    char *result = strndup(buf, rd);
    free(buf);
    return result;
 }

/* Loads a resource file and splits its directory via raw string pointers. */
XrmDatabase
XrmGetFileDatabase(_Xconst char *__null_terminated _Nullable filename)
{
    XrmDatabase db;
    if (!filename) return NULL;
    char *__null_terminated _Nullable str = read_in_file(filename);
    if (!str) return NULL;
    db = new_database();
    if (!db) {
        free(str);
        return NULL;
    }
    {
        char *__null_terminated _Nullable dir = strdup(filename);
        if (!dir) { free(str); free(db); return NULL; }
        char *__null_terminated _Nullable slash = strrchr(dir, '/');
        if (slash) slash[0] = 0;
        parse_database_in(db, str, True, slash ? dir : NULL, 0, NULL);
        free(dir);
    }
    free(str);
    return db;
 }

void
XrmPutLineResource(XrmDatabase _Nullable *pdb, const char *__null_terminated line)
{
    XrmDatabase db;

    if (!pdb || !line)
        return;
    if (!*pdb) {
        *pdb = new_database();
        if (!*pdb)
            return;
    }
    db = *pdb;
    parse_database(db, line, False);
 }

/* =========================================================== db management */

void
XrmCombineDatabase(XrmDatabase source, XrmDatabase *_Nullable target, Bool override)
{
    XrmDatabase into;

    if (!target)
        return;
    if (!*target) {
        *target = source;
        return;
    }
    into = *target;
    if (!source || source == into)
        return;

    RmEntry *__single e = ((RmEntry *__single)(source->entries));
    while (e) {
        RmEntry *__single next = ((RmEntry *__single)(e->next));
        RmEntry *__single match = ((RmEntry *__single)(NULL));

        for (RmEntry *__single t = ((RmEntry *__single)(into->entries)); t; t = t->next) {
            if (t->n == e->n && entry_key_equal(t, e->bindings, e->quarks)) {
                match = t;
                break;
            }
        }
        if (match) {
            if (override) {
                free(match->value);
                match->type = e->type;
                match->size = e->size;
                match->value = e->value;
                e->value = NULL;
            }
            free_entry(e);
        } else {
            e->next = NULL;
            if (into->tail)
                into->tail->next = e;
            else
                into->entries = e;
            into->tail = e;
        }
        e = next;
    }
    source->entries = NULL;
    source->tail = NULL;
    destroy_database(source);
 }

void
XrmMergeDatabases(XrmDatabase source, XrmDatabase *_Nullable target)
{
    XrmCombineDatabase(source, target, True);
 }

/* Loads/merges a resource file with raw directory-string handling. */
Status
XrmCombineFileDatabase(_Xconst char *__null_terminated _Nullable filename,
                       XrmDatabase *target, Bool override)
{
    char *__null_terminated _Nullable str;
    XrmDatabase db;

    if (!target || !filename)
        return 0;
    str = read_in_file(filename);
    if (!str)
        return 0;

    if (override) {
        db = *target;
        if (!db) {
            db = new_database();
            if (db) *target = db;
        }
    } else {
        db = new_database();
    }
    if (!db) {
        free(str);
        return 0;
    }
    {
        char *__null_terminated _Nullable dir = strdup(filename);
        if (!dir) { free(str); free(db); return 0; }
        char *__null_terminated _Nullable slash = strrchr(dir, '/');
        if (slash) slash[0] = 0;
        parse_database_in(db, str, True, slash ? dir : NULL, 0, NULL);
        free(dir);
    }
    free(str);

    if (!override)
        XrmCombineDatabase(db, target, False);
    return 1;
 }

/* ================================================================ lookups */

Bool
XrmQGetResource(XrmDatabase db, XrmNameList quark_name,
                XrmClassList quark_class, XrmRepresentation *_Nullable quark_type_return,
                XrmValue *_Nullable value_return)
{
    int m;
    XrmQuark *__single zero_classes = ((XrmQuark *__single)(NULL));
    XrmClassList classes = quark_class;

    xrm_init_once();
    m = quark_list_len(quark_name);
    if (classes == NULL && m > 0) {
        zero_classes = (XrmQuark *)calloc((size_t)m, sizeof(XrmQuark));
        if (!zero_classes) {
            if (quark_type_return) *quark_type_return = NULLQUARK;
            if (value_return) { value_return->addr = (XPointer)NULL; value_return->size = 0; }
            return False;
        }
        classes = zero_classes;
    }

    RmEntry *__single e = ((RmEntry *__single)(best_match(db, quark_name, classes, m)));
    free(zero_classes);

    if (e) {
        if (quark_type_return)
            *quark_type_return = e->type;
        if (value_return) {
            value_return->addr = (XPointer)e->value;
            value_return->size = e->size;
        }
        return True;
    }
    if (quark_type_return)
        *quark_type_return = NULLQUARK;
    if (value_return) {
        value_return->addr = (XPointer)NULL;
        value_return->size = 0;
    }
    return False;
 }

Bool
XrmGetResource(XrmDatabase db, _Xconst char *__null_terminated _Nullable name_str,
               _Xconst char *__null_terminated _Nullable class_str,
               char *_Nullable *pType_str, XrmValue *pValue)
{
    XrmQuark *__single names;
    XrmQuark *__single classes;
    XrmRepresentation type = NULLQUARK;
    Bool result;

    xrm_init_once();

    size_t nlen = strlen(name_str ? name_str : "");
    size_t clen = strlen(class_str ? class_str : "");
    size_t qcap = (nlen > clen ? nlen : clen) + 2;
    names = (XrmQuark *)calloc(qcap, sizeof(XrmQuark));
    classes = (XrmQuark *)calloc(qcap, sizeof(XrmQuark));
    if (!names || !classes) {
        free(names);
        free(classes);
        if (pType_str)
            *pType_str = NULLSTRING;
        if (pValue) {
            pValue->addr = (XPointer)NULL;
            pValue->size = 0;
        }
        return False;
    }

    XrmStringToQuarkList(name_str, names);
    XrmStringToQuarkList(class_str, classes);

    result = XrmQGetResource(db, names, classes, &type, pValue);
    if (pType_str)
        *pType_str = XrmQuarkToString(type);

    free(names);
    free(classes);
    return result;
 }

/* The search list is the query itself, kept in the caller's array:
 *   [0] a marker, [1] the database, [2] n, then n names and n classes.
 * As in libX11, False means the array is too short, and Xt grows it and
 * asks again -- so nothing is allocated (one allocation per call used to
 * accumulate on the database for its lifetime). */
static char search_marker;

/* Encodes libX11 search-list entries as forged pointer/word slots in the
 * caller XrmHashTable array; audited ABI layout boundary. */
Bool
XrmQGetSearchList(XrmDatabase db, XrmNameList names, XrmClassList classes,
                  XrmHashTable *list_return, int list_length)
{
    int n = quark_list_len(names);

    if (!list_return || list_length < 1)
        return False;
    if (!db) {
        *RES_AT(XrmHashTable, list_return, 0) = MW_FORGE_PTR(XrmHashTable, 0);
        return True;
    }
    if (list_length < 3 + 2 * n)
        return False;
    *RES_AT(XrmHashTable, list_return, 0) =
        MW_FORGE_PTR(XrmHashTable, &search_marker);
    *RES_AT(XrmHashTable, list_return, 1) = MW_FORGE_PTR(XrmHashTable, db);
    *RES_AT(XrmHashTable, list_return, 2) = MW_FORGE_PTR(XrmHashTable, (uintptr_t)n);
    for (int i = 0; i < n; i++) {
        *RES_AT(XrmHashTable, list_return, 3 + i) =
            MW_FORGE_PTR(XrmHashTable,
                         (uintptr_t)*RES_AT(const XrmQuark, names, i));
        *RES_AT(XrmHashTable, list_return, 3 + n + i) =
            MW_FORGE_PTR(XrmHashTable,
                         (uintptr_t)(classes
                             ? *RES_AT(const XrmQuark, classes, i)
                             : NULLQUARK));
    }
    return True;
}

/* Decodes the libX11 search-list pointer/word layout and builds raw quark
 * query arrays. */
Bool
XrmQGetSearchResource(XrmHashTable *searchList, XrmName name, XrmClass class,
                      XrmRepresentation *pType, XrmValue *pValue)
{
    if (!searchList ||
        *RES_AT(const XrmHashTable, searchList, 0) !=
            MW_FORGE_PTR(XrmHashTable, &search_marker)) {
        if (pType)
            *pType = NULLQUARK;
        if (pValue) {
            pValue->addr = MW_FORGE_PTR(XPointer, 0);
            pValue->size = 0;
        }
        return False;
    }
    XrmDatabase db = MW_FORGE_PTR(XrmDatabase,
                                  *RES_AT(const XrmHashTable, searchList, 1));
    int n = (int)(intptr_t)*RES_AT(const XrmHashTable, searchList, 2);
    XrmQuark nstack[32], cstack[32];
    XrmQuark *__single qn = nstack, *qc = cstack;
    if (n + 2 > 32) {
        qn = malloc((size_t)(n + 2) * sizeof *qn);
        qc = malloc((size_t)(n + 2) * sizeof *qc);
        if (!qn || !qc) {
            free(qn); free(qc);
            if (pType) *pType = NULLQUARK;
            if (pValue) {
                pValue->addr = MW_FORGE_PTR(XPointer, 0);
                pValue->size = 0;
            }
            return False;
        }
    }
    for (int i = 0; i < n; i++) {
        *RES_AT(XrmQuark, qn, i) = (XrmQuark)(intptr_t)
            *RES_AT(const XrmHashTable, searchList, 3 + i);
        *RES_AT(XrmQuark, qc, i) = (XrmQuark)(intptr_t)
            *RES_AT(const XrmHashTable, searchList, 3 + n + i);
    }
    *RES_AT(XrmQuark, qn, n) = name;
    *RES_AT(XrmQuark, qc, n) = class;
    *RES_AT(XrmQuark, qn, n + 1) = NULLQUARK;
    *RES_AT(XrmQuark, qc, n + 1) = NULLQUARK;
    Bool result = XrmQGetResource(db, qn, qc, pType, pValue);
    if (qn != nstack) { free(qn); free(qc); }
    return result;
}

/* =========================================================== enumeration */

typedef Bool (*XrmEnumProc)(XrmDatabase *, XrmBindingList, XrmQuarkList,
                            XrmRepresentation *, XrmValue *, XPointer);

/* Match a name/class prefix against the start of an entry.  Returns True when
 * the prefix is consumed and the residual length satisfies the mode. */
/* Recursive enumeration-prefix matcher. */
static Bool
enum_match_rec(const RmEntry *e, int ei, int qi, XrmQuarkList names,
               XrmQuarkList classes, int m, int mode, int *remaining)
{
    XrmQuark v;
    if (!e->quarks || !e->bindings || !names || !classes || !remaining)
        return False;
    if (qi == m) {
        int rem = e->n - ei;
        if (mode == XrmEnumAllLevels || rem == 1) {
            *remaining = rem;
            return True;
        }
        return False;
    }
    if (ei >= e->n)
        return False;

    v = *RES_AT(const XrmQuark, e->quarks, ei);
    if (*RES_AT(const XrmBinding, e->bindings, ei) == XrmBindTightly) {
        if (match_rank(v, *RES_AT(const XrmQuark, names, qi),
                       *RES_AT(const XrmQuark, classes, qi), True) < 0)
            return False;
        return enum_match_rec(e, ei + 1, qi + 1, names, classes, m, mode,
                              remaining);
    } else {
        int j;
        for (j = qi; j < m; j++) {
            if (match_rank(v, *RES_AT(const XrmQuark, names, j),
                           *RES_AT(const XrmQuark, classes, j), False) < 0)
                continue;
            if (enum_match_rec(e, ei + 1, j + 1, names, classes, m, mode,
                               remaining))
                return True;
        }
        return False;
    }
 }

/* Walks database entries and invokes the caller callback with copied
 * binding/quark arrays. */
Bool
XrmEnumerateDatabase(XrmDatabase db, XrmNameList name_prefix,
                     XrmClassList class_prefix, int mode, XrmEnumProc proc,
                     XPointer closure)
{
    int m;
    RmEntry *__single e;

    if (!db || !proc)
        return False;
    xrm_init_once();

    m = quark_list_len(name_prefix);
    if (!class_prefix && m > 0) class_prefix = name_prefix;
    for (e = db->entries; e; e = e->next) {
        int remaining = 0;

        if (!enum_match_rec(e, 0, 0, name_prefix, class_prefix, m, mode,
                            &remaining))
            continue;
        if (!e->bindings || !e->quarks)
            continue;

        XrmBinding *__single bindings =
            malloc((size_t)(e->n + 1) * sizeof(XrmBinding));
        XrmQuark *__single quarks =
            malloc((size_t)(e->n + 1) * sizeof(XrmQuark));
        if (!bindings || !quarks) {
            free(bindings);
            free(quarks);
            continue;
        }
        for (int i = 0; i < e->n; i++) {
            *RES_AT(XrmBinding, bindings, i) =
                *RES_AT(const XrmBinding, e->bindings, i);
            *RES_AT(XrmQuark, quarks, i) =
                *RES_AT(const XrmQuark, e->quarks, i);
        }
        *RES_AT(XrmBinding, bindings, e->n) = XrmBindTightly;
        *RES_AT(XrmQuark, quarks, e->n) = NULLQUARK;

        XrmValue v;
        v.addr = (XPointer)e->value;
        v.size = e->size;
        XrmRepresentation t = e->type;
        Bool stop = (*proc)(&db, bindings, quarks, &t, &v, closure);

        free(bindings);
        free(quarks);
        if (stop)
            return True;
    }
    return False;
 }

/* ========================================================== file writing */

/* Walks raw binding/quark arrays while printing resource names. */
static void
dump_binding_quarks(FILE *f, XrmBindingList bindings, XrmQuarkList quarks)
{
    Bool seen = False;
    for (int i = 0; *RES_AT(const XrmQuark, quarks, i) != NULLQUARK; i++) {
        if (*RES_AT(const XrmBinding, bindings, i) == XrmBindLoosely)
            fputc('*', f);
        else if (seen)
            fputc('.', f);
        seen = True;
        fputs(XrmQuarkToString(*RES_AT(const XrmQuark, quarks, i)), f);
    }
}

/* Prints a resource value from its legacy addr/size pair. */
static void
dump_value(FILE *f, XrmRepresentation type, XrmValue *value)
{
    unsigned int i = value->size;
    if (!value->addr) return;
    const unsigned char *__single s = (const unsigned char *)value->addr;
    if (type == quark_String) {
        if (i)
            i--;                  /* drop the trailing NUL */
    }
    if (i && (*s == ' ' || *s == '\t'))
        fputc('\\', f);           /* preserve leading whitespace */
    for (unsigned int k = 0; k < i; k++) {
        unsigned char c = *RES_AT(const unsigned char, s, k);
        if (c == '\n')
            fputs("\\n", f);
        else if (c == '\\')
            fputs("\\\\", f);
        else if ((c < ' ' && c != '\t') || (c >= 0x7f && c < 0xa0))
            fprintf(f, "\\%03o", c);
        else
            fputc(c, f);
    }
 }

/* Enumeration callback invoking the raw value/name dump helpers. */
static Bool
dump_proc(XrmDatabase *db, XrmBindingList bindings, XrmQuarkList quarks,
          XrmRepresentation *type, XrmValue *value, XPointer closure)
{
    FILE *__single f = MW_FORGE_PTR(FILE *, closure);

    (void)db;
    dump_binding_quarks(f, bindings, quarks);
    if (*type == quark_String)
        fputs(":\t", f);
    else {
        fputc('=', f);
        const char *ts = XrmQuarkToString(*type);
        for (size_t i = 0;; i++) {
            char c = *MW_AT(const char, ts, i);
            if (!c) break;
            fputc(c, f);
        }
        fputs(":\t", f);
    }
    dump_value(f, *type, value);
    fputc('\n', f);
    return ferror(f) != 0;
}

/* Opens the output file and enumerates raw entries through dump_proc. */
void
XrmPutFileDatabase(XrmDatabase db, const char *__null_terminated fileName _Noescape)
{
    FILE *__single f;
    XrmQuark empty = NULLQUARK;

    if (!db || !fileName)
        return;
    f = fopen(fileName, "w");
    if (!f)
        return;
    xrm_init_once();
    XrmEnumerateDatabase(db, &empty, &empty, XrmEnumAllLevels, dump_proc,
                         MW_FORGE_PTR(XPointer, f));
    fclose(f);
}
/* ========================================================= display hooks */

/* Access the Xlib display's private resource-database slot through the legacy
 * _XPrivDisplay ABI; the public Display type is opaque here. */
static XrmDatabase *xrm_db_slot(Display *display)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(display)));
    return &dp->db;
}


XrmDatabase
XrmGetDatabase(Display *display)
{
    return *xrm_db_slot(display);
 }

void
XrmSetDatabase(Display *display, XrmDatabase database)
{
    *xrm_db_slot(display) = database;
 }

const char *
XrmLocaleOfDatabase(XrmDatabase database)
{
    (void)database;
    return "C";
 }

void
XrmDestroyDatabase(XrmDatabase _Nullable db)
{
    destroy_database(db);
 }

/* ====================================================== command line parse */

/* Builds prefix + specifier binding/quark arrays for command options. */
static void
put_command_resource(XrmDatabase *pdb, XrmQuark prefix, const char *specifier,
                     const char *value)
{
    size_t cap = strlen(specifier ? specifier : "") + 3;
    XrmBinding *__single bindings = malloc(cap * sizeof(XrmBinding));
    XrmQuark *__single quarks = malloc(cap * sizeof(XrmQuark));

    if (!bindings || !quarks) {
        free(bindings);
        free(quarks);
        return;
    }
    *RES_AT(XrmBinding, bindings, 0) = XrmBindTightly;
    *RES_AT(XrmQuark, quarks, 0) = prefix;
    XrmStringToBindingQuarkList(specifier ? specifier : "",
                                RES_AT(XrmBinding, bindings, 1),
                                RES_AT(XrmQuark, quarks, 1));
    XrmQPutStringResource(pdb, bindings, quarks, value ? value : "");
    free(bindings);
    free(quarks);
 }

/* Legacy argv parser walking raw char** pointers and option descriptor
 * arrays; audited command-line ABI boundary. */
void
XrmParseCommand(XrmDatabase *pdb, XrmOptionDescList options, int num_options,
                const char *prefix, int *argc, char **argv)
{__unsafe { 
    enum { DontCare, Check, NotSorted, Sorted } table_is_sorted;
    int myargc;
    char **__single argsave;
    char **__single argend;
    XrmQuark qprefix;
    int foundOption;
    int matches;
    int i;
    char *__single optP;
    char *__single argP;
    char optchar;
    char argchar = 0;

    if (!pdb || !argc || !argv)
        return;

    xrm_init_once();
    if (!*pdb) {
        *pdb = new_database();
        if (!*pdb)
            return;
    }

    myargc = *argc;
    argend = ((char * *)mw_forge((( (char *__unsafe_indexable)(argv)) + (myargc))));
    argsave = (argv = ((char **)mw_forge((( (char * *__unsafe_indexable)(argv)) + (1)))));             /* keep argv[0] (program name) */
    qprefix = XrmStringToName(prefix ? prefix : "");

    table_is_sorted = (myargc > 2) ? Check : DontCare;

    for (--myargc; myargc > 0; --myargc, (argv = ((char **)mw_forge((( (char * *__unsafe_indexable)(argv)) + (1)))))) {
        foundOption = 0;
        matches = 0;
        argP = NULL;

        for (i = 0; i < num_options; ++i) {
            if (table_is_sorted == Check && i > 0 &&
                strcmp(((XrmOptionDescRec *__unsafe_indexable)(options))[i].option, ((XrmOptionDescRec *__unsafe_indexable)(options))[i - 1].option) < 0)
                table_is_sorted = NotSorted;

            for (argP = *argv, optP = ((XrmOptionDescRec *__unsafe_indexable)(options))[i].option;
                 (optchar = *({ char *__mw_old = (optP); (optP) = ((char *)mw_forge((( (char *__unsafe_indexable)(optP)) + (1)))); __mw_old; })) && (argchar = *({ char *__mw_old = (argP); (argP) = ((char *)mw_forge((( (char *__unsafe_indexable)(argP)) + (1)))); __mw_old; })) &&
                 argchar == optchar;)
                ;

            if (!optchar) {
                if (!*argP || ((XrmOptionDescRec *__unsafe_indexable)(options))[i].argKind == XrmoptionStickyArg ||
                    ((XrmOptionDescRec *__unsafe_indexable)(options))[i].argKind == XrmoptionIsArg) {
                    matches = 1;
                    foundOption = i;
                    break;
                }
            } else if (!argchar) {
                matches++;
                foundOption = i;
            } else if (table_is_sorted == Sorted && optchar > argchar) {
                break;
            }

            if (table_is_sorted == Check && i > 0 &&
                strcmp(((XrmOptionDescRec *__unsafe_indexable)(options))[i].option, ((XrmOptionDescRec *__unsafe_indexable)(options))[i - 1].option) < 0)
                table_is_sorted = NotSorted;
        }
        if (table_is_sorted == Check && i >= num_options - 1)
            table_is_sorted = Sorted;

        /* The standard "-xrm resourcestring" request, honoured even when the
         * caller's option table does not list it. */
        if (matches != 1 &&
            (strcmp(*argv, "-xrm") == 0 || strcmp(*argv, "+xrm") == 0) &&
            myargc > 1) {
            (argv = ((char **)mw_forge((( (char * *__unsafe_indexable)(argv)) + (1)))));
            --myargc;
            --(*argc);
            --(*argc);
            XrmPutLineResource(pdb, *argv);
            continue;
        }

        if (matches == 1) {
            i = foundOption;
            switch (((XrmOptionDescRec *__unsafe_indexable)(options))[i].argKind) {
            case XrmoptionNoArg:
                --(*argc);
                put_command_resource(pdb, qprefix, ((XrmOptionDescRec *__unsafe_indexable)(options))[i].specifier,
                                     ((XrmOptionDescRec *__unsafe_indexable)(options))[i].value
                                         ? (const char *)((XrmOptionDescRec *__unsafe_indexable)(options))[i].value
                                         : "");
                break;

            case XrmoptionIsArg:
                --(*argc);
                put_command_resource(pdb, qprefix, ((XrmOptionDescRec *__unsafe_indexable)(options))[i].specifier, *argv);
                break;

            case XrmoptionStickyArg:
                --(*argc);
                put_command_resource(pdb, qprefix, ((XrmOptionDescRec *__unsafe_indexable)(options))[i].specifier,
                                     argP ? argP : "");
                break;

            case XrmoptionSepArg:
                if (myargc > 1) {
                    (argv = ((char **)mw_forge((( (char * *__unsafe_indexable)(argv)) + (1)))));
                    --myargc;
                    --(*argc);
                    --(*argc);
                    put_command_resource(pdb, qprefix, ((XrmOptionDescRec *__unsafe_indexable)(options))[i].specifier,
                                         *argv);
                } else {
                    *(({ char **__mw_old = (argsave); (argsave) = ((char **)mw_forge((( (char **__unsafe_indexable)(argsave)) + (1)))); __mw_old; })) = (*argv);
                }
                break;

            case XrmoptionResArg:
                if (myargc > 1) {
                    (argv = ((char **)mw_forge((( (char * *__unsafe_indexable)(argv)) + (1)))));
                    --myargc;
                    --(*argc);
                    --(*argc);
                    XrmPutLineResource(pdb, *argv);
                } else {
                    *(({ char **__mw_old = (argsave); (argsave) = ((char **)mw_forge((( (char **__unsafe_indexable)(argsave)) + (1)))); __mw_old; })) = (*argv);
                }
                break;

            case XrmoptionSkipArg:
                if (myargc > 1) {
                    --myargc;
                    *(({ char **__mw_old = (argsave); (argsave) = ((char **)mw_forge((( (char **__unsafe_indexable)(argsave)) + (1)))); __mw_old; })) = (*(({ char **__mw_old = (argv); (argv) = ((char **)mw_forge((( (char **__unsafe_indexable)(argv)) + (1)))); __mw_old; })));
                }
                *(({ char **__mw_old = (argsave); (argsave) = ((char **)mw_forge((( (char **__unsafe_indexable)(argsave)) + (1)))); __mw_old; })) = (*argv);
                break;

            case XrmoptionSkipLine:
                for (; myargc > 0; myargc--)
                    *(({ char **__mw_old = (argsave); (argsave) = ((char **)mw_forge((( (char **__unsafe_indexable)(argsave)) + (1)))); __mw_old; })) = (*(({ char **__mw_old = (argv); (argv) = ((char **)mw_forge((( (char **__unsafe_indexable)(argv)) + (1)))); __mw_old; })));
                break;

            case XrmoptionSkipNArgs: {
                int j = 1 + (int)(intptr_t)((XrmOptionDescRec *__unsafe_indexable)(options))[i].value;
                if (j > myargc)
                    j = myargc;
                for (; j > 0; j--) {
                    *(({ char **__mw_old = (argsave); (argsave) = ((char **)mw_forge((( (char **__unsafe_indexable)(argsave)) + (1)))); __mw_old; })) = (*(({ char **__mw_old = (argv); (argv) = ((char **)mw_forge((( (char **__unsafe_indexable)(argv)) + (1)))); __mw_old; })));
                    myargc--;
                }
                ({ char ** __mw_old = (argv); (argv) = ((char **)mw_forge((( (char * *__unsafe_indexable)(argv)) - (1)))); __mw_old; });           /* the loop increment steps one too far */
                myargc++;
                break;
            }

            default:
                *(({ char **__mw_old = (argsave); (argsave) = ((char **)mw_forge((( (char **__unsafe_indexable)(argsave)) + (1)))); __mw_old; })) = (*argv);
                break;
            }
        } else {
            *(({ char **__mw_old = (argsave); (argsave) = ((char **)mw_forge((( (char **__unsafe_indexable)(argsave)) + (1)))); __mw_old; })) = (*argv);   /* compress arglist */
        }
    }

    if (argsave < argend)
        *argsave = NULL;
 }}
