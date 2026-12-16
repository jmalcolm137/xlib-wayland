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

/* ================================================================== quarks */

typedef struct QuarkNode {
    struct QuarkNode *_Unchecked _Nullable next;
    unsigned long     hash;
    XrmQuark          quark;
    char             *_Unchecked _Nullable name;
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
/* Grows the process-global raw char** quark-name table with realloc. */
static Bool
grow_quarks(int need)
{__unsafe { 
    int ncap = quark_cap ? quark_cap : 64;
    char **__single nn;

    while (ncap <= need)
        ncap *= 2;
    nn = (char **)realloc(quark_names, (size_t)ncap * sizeof(char *));
    if (!nn)
        return False;
    quark_names = nn;
    quark_cap = ncap;
    return True;
 }}

/* Interns into the locked global quark table; raw bucket/node/name-pointer
 * mutation stays together at this allocation boundary. */
static XrmQuark
intern(const char *__null_terminated s)
{__unsafe { 
    unsigned long h;
    QuarkNode *__single n;
    XrmQuark q;
    char *__single copy;
    QuarkNode *__single node;

    if (!s)
        return NULLQUARK;

    h = hash_string(s);
    pthread_mutex_lock(&quark_lock);
    for (n = ((QuarkNode * *__unsafe_indexable)(quark_buckets))[h % QUARK_BUCKETS]; n; n = n->next)
        if (n->hash == h && strcmp(n->name, s) == 0) {
            q = n->quark;
            pthread_mutex_unlock(&quark_lock);
            return q;
        }

    q = (XrmQuark)(quark_count + 1);
    if (q >= quark_cap && !grow_quarks((int)q)) {
        pthread_mutex_unlock(&quark_lock);
        return NULLQUARK;
    }

    copy = (char *)malloc(strlen(s) + 1);
    if (!copy) {
        pthread_mutex_unlock(&quark_lock);
        return NULLQUARK;
    }
    strcpy(copy, s);

    node = (QuarkNode *)malloc(sizeof(*node));
    if (!node) {
        free(copy);
        pthread_mutex_unlock(&quark_lock);
        return NULLQUARK;
    }
    node->hash = h;
    node->quark = q;
    node->name = copy;
    node->next = ((QuarkNode * *__unsafe_indexable)(quark_buckets))[h % QUARK_BUCKETS];
    ((QuarkNode * *__unsafe_indexable)(quark_buckets))[h % QUARK_BUCKETS] = node;
    ((char * *__unsafe_indexable)(quark_names))[q] = copy;
    quark_count = (int)q;
    pthread_mutex_unlock(&quark_lock);
    return q;
 }}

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

/* Scans a NULLQUARK-terminated raw XrmQuarkList. */
static int
quark_list_len(XrmQuarkList q)
{__unsafe { 
    int n = 0;
    if (q)
        while (((int *__unsafe_indexable)(q))[n] != NULLQUARK)
            n++;
    return n;
 }}

/* =========================================== string -> quark list parsing */

/* Destructively tokenizes a legacy C string with pointer walks into the raw
 * caller quark array. */
void
XrmStringToQuarkList(_Xconst char *__null_terminated _Nullable name,
                     XrmQuarkList quarks)
{__unsafe { 
    const char *__single start;
    const char *__single p;

    if (!quarks)
        return;
    if (!name) {
        ((int *__unsafe_indexable)(quarks))[0] = NULLQUARK;
        return;
    }

    start = mw_cstr(name);
    p = mw_cstr(name);
    {
        int have = 0;
        for (;;) {
            char c = *p;
            if (c == '.' || c == '*' || c == '\0') {
                if (p > start) {
                    size_t len = (size_t)(p - start);
                    char *__single tmp = mw_cstr((char *)malloc(len + 1));
                    if (tmp) {
                        mw_memcpy(tmp, start, len);
                        ((char *__unsafe_indexable)(tmp))[len] = '\0';
                        ((int *__unsafe_indexable)(quarks))[have++] = intern(tmp);
                        free(tmp);
                    } else {
                        ((int *__unsafe_indexable)(quarks))[have++] = NULLQUARK;
                    }
                }
                if (c == '\0')
                    break;
                start = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1))));
            }
            ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
        }
        ((int *__unsafe_indexable)(quarks))[have] = NULLQUARK;
    }
 }}

/* Destructively tokenizes a legacy C string with pointer walks into the raw
 * caller binding/quark arrays. */
void
XrmStringToBindingQuarkList(_Xconst char *__null_terminated _Nullable name,
                            XrmBindingList bindings, XrmQuarkList quarks)
{__unsafe { 
    const char *__single start;
    const char *__single p;
    XrmBinding binding;

    if (!quarks)
        return;
    if (!bindings) {
        XrmStringToQuarkList(name, quarks);
        return;
    }
    if (!name) {
        ((int *__unsafe_indexable)(quarks))[0] = NULLQUARK;
        return;
    }

    start = mw_cstr(name);
    p = mw_cstr(name);
    binding = XrmBindTightly;
    {
        int have = 0;
        for (;;) {
            char c = *p;
            if (c == '.' || c == '*' || c == '\0') {
                if (p > start) {
                    size_t len = (size_t)(p - start);
                    char *__single tmp = mw_cstr((char *)malloc(len + 1));
                    if (tmp) {
                        mw_memcpy(tmp, start, len);
                        ((char *__unsafe_indexable)(tmp))[len] = '\0';
                        ((XrmBinding *__unsafe_indexable)(bindings))[have] = binding;
                        ((int *__unsafe_indexable)(quarks))[have] = intern(tmp);
                        free(tmp);
                    } else {
                        ((XrmBinding *__unsafe_indexable)(bindings))[have] = binding;
                        ((int *__unsafe_indexable)(quarks))[have] = NULLQUARK;
                    }
                    have++;
                    binding = XrmBindTightly;
                }
                if (c == '\0')
                    break;
                start = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1))));
                if (c == '*')
                    binding = XrmBindLoosely;
            }
            ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
        }
        ((int *__unsafe_indexable)(quarks))[have] = NULLQUARK;
    }
 }}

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

/* Compares legacy quark/binding arrays by raw indexing. */
static Bool
entry_key_equal(const RmEntry *e, XrmBindingList _Nullable bindings,
                XrmQuarkList _Nullable quarks)
{__unsafe { 
    int i;
    for (i = 0; i < e->n; i++)
        if (((XrmQuark *__unsafe_indexable)(e->quarks))[i] != ((int *__unsafe_indexable)(quarks))[i])
            return False;
    for (i = 0; i < e->n; i++) {
        XrmBinding b = bindings ? ((XrmBinding *__unsafe_indexable)(bindings))[i] : XrmBindTightly;
        if (((XrmBinding *__unsafe_indexable)(e->bindings))[i] != b)
            return False;
    }
    return True;
 }}

/* Allocates/copies raw entry quark, binding and value buffers; audited
 * database-entry ownership boundary. */
static void
put_entry(XrmDatabase db, XrmBindingList bindings, XrmQuarkList quarks,
          XrmRepresentation type, XrmValue *value)
{__unsafe { 
    int n;
    RmEntry *__single e;
    unsigned int sz;
    char *__single copy = mw_cstr(NULL);

    if (!db || !quarks || ((int *__unsafe_indexable)(quarks))[0] == NULLQUARK)
        return;
    n = quark_list_len(quarks);
    if (n <= 0)
        return;

    for (e = db->entries; e; e = e->next) {
        if (e->n == n && entry_key_equal(e, bindings, quarks)) {
            free(e->value);
            e->value = NULL;
            e->size = 0;
            sz = value ? value->size : 0;
            if (sz && value && value->addr) {
                copy = (char *)malloc((size_t)sz + 1);
                if (!copy)
                    return;
                mw_memcpy(copy, value->addr, sz);
                ((char *__unsafe_indexable)(copy))[sz] = '\0';
            }
            e->type = type;
            e->size = sz;
            e->value = copy;
            return;
        }
    }

    e = (RmEntry *)calloc(1, sizeof(*e));
    if (!e)
        return;
    e->n = n;
    e->bindings = (XrmBinding *)malloc((size_t)n * sizeof(XrmBinding));
    e->quarks = (XrmQuark *)malloc((size_t)n * sizeof(XrmQuark));
    if (!e->bindings || !e->quarks) {
        free_entry(e);
        return;
    }
    if (bindings) {
        mw_memcpy(e->bindings, bindings, (size_t)n * sizeof(XrmBinding));
    } else {
        int i;
        for (i = 0; i < n; i++)
            ((XrmBinding *__unsafe_indexable)(e->bindings))[i] = XrmBindTightly;
    }
    mw_memcpy(e->quarks, quarks, (size_t)n * sizeof(XrmQuark));

    sz = value ? value->size : 0;
    if (sz && value && value->addr) {
        e->value = (char *)malloc((size_t)sz + 1);
        if (!e->value) {
            free_entry(e);
            return;
        }
        mw_memcpy(e->value, value->addr, sz);
        ((char *__unsafe_indexable)(e->value))[sz] = '\0';
    }
    e->type = type;
    e->size = sz;

    if (db->tail)
        db->tail->next = e;
    else
        db->entries = e;
    db->tail = e;
 }}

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
/* Recursive wildcard matcher indexing legacy quark/rank arrays directly. */
static Bool
match_rec(const RmEntry *e, int ei, int qi, XrmQuarkList names,
          XrmQuarkList classes, int m, int *ranks)
{__unsafe { 
    XrmQuark v;

    if (ei == e->n)
        return qi == m;
    if (qi > m)
        return False;

    v = ((XrmQuark *__unsafe_indexable)(e->quarks))[ei];
    if (((XrmBinding *__unsafe_indexable)(e->bindings))[ei] == XrmBindTightly) {
        int r;
        int old;
        if (qi >= m)
            return False;
        r = match_rank(v, ((int *__unsafe_indexable)(names))[qi], ((int *__unsafe_indexable)(classes))[qi], True);
        if (r < 0)
            return False;
        old = ((int *__unsafe_indexable)(ranks))[qi];
        ((int *__unsafe_indexable)(ranks))[qi] = r;
        if (match_rec(e, ei + 1, qi + 1, names, classes, m, ranks))
            return True;
        ((int *__unsafe_indexable)(ranks))[qi] = old;
        return False;
    } else {
        int j;
        for (j = qi; j < m; j++) {
            int r = match_rank(v, ((int *__unsafe_indexable)(names))[j], ((int *__unsafe_indexable)(classes))[j], False);
            int old;
            if (r < 0)
                continue;
            old = ((int *__unsafe_indexable)(ranks))[j];
            ((int *__unsafe_indexable)(ranks))[j] = r;
            if (match_rec(e, ei + 1, j + 1, names, classes, m, ranks))
                return True;
            ((int *__unsafe_indexable)(ranks))[j] = old;
        }
        return False;
    }
 }}

static int
cmp_ranks(const int *__counted_by(n) a, const int *__counted_by(n) b, int n)
{
    for (int i = 0; i < n; i++)
        if (a[i] != b[i])
            return a[i] - b[i];
    return 0;
 }

/* Evaluates all entries against raw query/rank arrays, using stack or heap
 * scratch arrays selected through a plain pointer. */
static RmEntry *
best_match(XrmDatabase db, XrmQuarkList names, XrmQuarkList classes, int m)
{__unsafe { 
    RmEntry *__single best = ((RmEntry *__single)(NULL));
    int stack_ranks[32], stack_best[32];
    int *__single ranks = ((int *__single)(m <= 32 ? stack_ranks : (int *)malloc((size_t)m * sizeof(int))));
    int *__single best_ranks = ((int *__single)(m <= 32 ? stack_best : (int *)malloc((size_t)m * sizeof(int))));
    RmEntry *__single e;

    xrm_init_once();
    if (!db || m <= 0 || !ranks || !best_ranks) {
        if (ranks != stack_ranks) free(ranks);
        if (best_ranks != stack_best) free(best_ranks);
        return NULL;
    }

    XrmQuark last_n = ((int *__unsafe_indexable)(names))[m - 1];
    XrmQuark last_c = classes ? ((int *__unsafe_indexable)(classes))[m - 1] : NULLQUARK;

    for (e = db->entries; e; e = e->next) {
        int i;
        if (e->n < 1)
            continue;
        /* Fast reject on the leaf quark: in Xrm the final component of a rule
         * must match the final component of the query (name, class, or '?'). */
        XrmQuark eq = ((XrmQuark *__unsafe_indexable)(e->quarks))[e->n - 1];
        if (eq != last_n && eq != last_c && eq != quark_ANY)
            continue;
        for (i = 0; i < m; i++)
            ((int *__unsafe_indexable)(ranks))[i] = RANK_SKIP;
        if (!match_rec(e, 0, 0, names, classes, m, ranks))
            continue;
        if (!best || cmp_ranks(ranks, best_ranks, m) < 0) {
            best = e;
            mw_memcpy(best_ranks, ranks, (size_t)m * sizeof(int));
        }
    }

    if (ranks != stack_ranks) free(ranks);
    if (best_ranks != stack_best) free(best_ranks);
    return best;
 }}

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
static char *
read_logical_line(const char **pp)
{__unsafe { 
    const char *__single p = mw_cstr(*pp);
    size_t cap = 128;
    size_t len = 0;
    char *__single b = mw_cstr((char *)malloc(cap));

    if (!b) {
        *pp = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (strlen(p)))));
        return NULL;
    }

    for (;;) {
        unsigned char c = (unsigned char)*p;
        if (c == '\0')
            break;
        if (c == '\n') {
            ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
            break;
        }
        if (c == '\r') {
            ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
            continue;
        }
        if (c == '\\') {
            if (((const char *__unsafe_indexable)(p))[1] == '\n') {
                (p = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (2)))));
                while (*p == ' ' || *p == '\t')
                    ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
                continue;
            }
            if (((const char *__unsafe_indexable)(p))[1] == '\r' && ((const char *__unsafe_indexable)(p))[2] == '\n') {
                (p = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (3)))));
                while (*p == ' ' || *p == '\t')
                    ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
                continue;
            }
        }
        if (len + 2 > cap) {
            size_t ncap = cap * 2;
            char *__single nb = mw_cstr((char *)realloc(b, ncap));
            if (!nb) {
                free(b);
                *pp = p;
                return NULL;
            }
            b = nb;
            cap = ncap;
        }
        ((char *__unsafe_indexable)(b))[len++] = (char)c;
        ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
    }
    ((char *__unsafe_indexable)(b))[len] = '\0';
    *pp = p;
    return b;
 }}

/* Process backslash escapes in a value in place; returns the same pointer. */
/* Escape expansion with in-place raw read/write character pointers. */
static char *
unescape_inplace(char *s)
{__unsafe { 
    char *__single r = mw_cstr(s);
    char *__single w = mw_cstr(s);

    while (*r) {
        if (*r == '\\') {
            ({ char * __mw_old = (r); (r) = ((char *)mw_forge((( (char *__unsafe_indexable)(r)) + (1)))); __mw_old; });
            if (*r == 'n') {
                *(({ char *__mw_old = (w); (w) = ((char *)mw_forge((( (char *__unsafe_indexable)(w)) + (1)))); __mw_old; })) = '\n';
                ({ char * __mw_old = (r); (r) = ((char *)mw_forge((( (char *__unsafe_indexable)(r)) + (1)))); __mw_old; });
            } else if (*r == '\\') {
                *(({ char *__mw_old = (w); (w) = ((char *)mw_forge((( (char *__unsafe_indexable)(w)) + (1)))); __mw_old; })) = '\\';
                ({ char * __mw_old = (r); (r) = ((char *)mw_forge((( (char *__unsafe_indexable)(r)) + (1)))); __mw_old; });
            } else if (*r >= '0' && *r <= '7') {
                int v = 0;
                int k = 0;
                while (k < 3 && *r >= '0' && *r <= '7') {
                    v = v * 8 + (*r - '0');
                    ({ char * __mw_old = (r); (r) = ((char *)mw_forge((( (char *__unsafe_indexable)(r)) + (1)))); __mw_old; });
                    k++;
                }
                *(({ char *__mw_old = (w); (w) = ((char *)mw_forge((( (char *__unsafe_indexable)(w)) + (1)))); __mw_old; })) = (char)v;
            } else if (*r == '\0') {
                break;
            } else {
                *(({ char *__mw_old = (w); (w) = ((char *)mw_forge((( (char *__unsafe_indexable)(w)) + (1)))); __mw_old; })) = *(({ char *__mw_old = (r); (r) = ((char *)mw_forge((( (char *__unsafe_indexable)(r)) + (1)))); __mw_old; }));
            }
        } else {
            *(({ char *__mw_old = (w); (w) = ((char *)mw_forge((( (char *__unsafe_indexable)(w)) + (1)))); __mw_old; })) = *(({ char *__mw_old = (r); (r) = ((char *)mw_forge((( (char *__unsafe_indexable)(r)) + (1)))); __mw_old; }));
        }
    }
    *w = '\0';
    return s;
 }}

/* Destructive resource-line tokenizer using strchr/pointer trimming. */
static void
parse_one_line(XrmDatabase db, char *line)
{__unsafe { 
    char *__single colon;
    char *__single lhs;
    char *__single rhs;
    char *__single eq;
    XrmRepresentation type = NULLQUARK;
    size_t cap;
    XrmBinding *__single bindings;
    XrmQuark *__single quarks;
    XrmValue value;

    colon = mw_cstr(strchr(line, ':'));
    if (!colon)
        return;
    *colon = '\0';
    lhs = line;
    rhs = ((char *)mw_forge((( (char *__unsafe_indexable)(colon)) + (1))));

    while (*lhs == ' ' || *lhs == '\t')
        ({ char * __mw_old = (lhs); (lhs) = ((char *)mw_forge((( (char *__unsafe_indexable)(lhs)) + (1)))); __mw_old; });
    {
        size_t l = strlen(lhs);
        while (l > 0 && (((char *__unsafe_indexable)(lhs))[l - 1] == ' ' || ((char *__unsafe_indexable)(lhs))[l - 1] == '\t'))
            ((char *__unsafe_indexable)(lhs))[--l] = '\0';
    }
    if (!*lhs)
        return;

    xrm_init_once();
    type = quark_String;

    eq = mw_cstr(strchr(lhs, '='));
    if (eq) {
        char *__single t = mw_cstr(((char *)mw_forge((( (char *__unsafe_indexable)(eq)) + (1)))));
        size_t l;
        *eq = '\0';
        while (*t == ' ' || *t == '\t')
            ({ char * __mw_old = (t); (t) = ((char *)mw_forge((( (char *__unsafe_indexable)(t)) + (1)))); __mw_old; });
        l = strlen(t);
        while (l > 0 && (((char *__unsafe_indexable)(t))[l - 1] == ' ' || ((char *__unsafe_indexable)(t))[l - 1] == '\t'))
            ((char *__unsafe_indexable)(t))[--l] = '\0';
        if (*t)
            type = XrmStringToQuark(t);
        l = strlen(lhs);
        while (l > 0 && (((char *__unsafe_indexable)(lhs))[l - 1] == ' ' || ((char *__unsafe_indexable)(lhs))[l - 1] == '\t'))
            ((char *__unsafe_indexable)(lhs))[--l] = '\0';
    }

    while (*rhs == ' ' || *rhs == '\t')
        ({ char * __mw_old = (rhs); (rhs) = ((char *)mw_forge((( (char *__unsafe_indexable)(rhs)) + (1)))); __mw_old; });
    rhs = unescape_inplace(rhs);

    cap = strlen(lhs) + 2;
    bindings = (XrmBinding *)malloc(cap * sizeof(XrmBinding));
    quarks = (XrmQuark *)malloc(cap * sizeof(XrmQuark));
    if (!bindings || !quarks) {
        free(bindings);
        free(quarks);
        return;
    }
    XrmStringToBindingQuarkList(lhs, bindings, quarks);

    value.addr = (XPointer)rhs;
    value.size = (unsigned int)(strlen(rhs) + 1);
    put_entry(db, bindings, quarks, type, &value);

    free(bindings);
    free(quarks);
 }}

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

/* Resolves #include path strings and reads included files through raw
 * character pointer slices. */
static void include_file(XrmDatabase db, const char *line,
                         const char *__null_terminated _Nullable dir,
                         int depth, int *includes)
{__unsafe { 
    const char *__single q = mw_cstr(strchr(line, '"'));
    const char *__single e = mw_cstr(q ? strchr(((const char *)mw_forge((( (const char *__unsafe_indexable)(q)) + (1)))), '"') : NULL);
    if (!q || !e || e == ((const char *)mw_forge((( (const char *__unsafe_indexable)(q)) + (1)))) || depth >= 100 ||
        ++*includes > XRM_MAX_INCLUDES)
        return;
    size_t nlen = (size_t)(e - q - 1);
    size_t dlen = (((const char *__unsafe_indexable)(q))[1] != '/' && dir) ? strlen(dir) : 0;
    char *__single path = mw_v(malloc(dlen + 1 + nlen + 1));
    if (!path)
        return;
    if (dlen) {
        mw_memcpy(path, dir, dlen);
        ((char *__unsafe_indexable)(path))[dlen] = '/';
        mw_memcpy(((char *)mw_forge((( (char *__unsafe_indexable)(((char *)mw_forge((( (char *__unsafe_indexable)(path)) + (dlen)))))) + (1)))), ((const char *)mw_forge((( (const char *__unsafe_indexable)(q)) + (1)))), nlen);
        ((char *__unsafe_indexable)(path))[dlen + 1 + nlen] = 0;
    } else {
        mw_memcpy(path, ((const char *)mw_forge((( (const char *__unsafe_indexable)(q)) + (1)))), nlen);
        ((char *__unsafe_indexable)(path))[nlen] = 0;
    }
    char *__single text = mw_cstr(read_in_file(path));
    if (text) {
        char *__single slash = mw_cstr(strrchr(path, '/'));
        if (slash) *slash = 0;
        parse_database_in(db, text, True, slash ? path : NULL, depth + 1,
                          includes);
        free(text);
    }
    free(path);
 }}

/* Wrapper around the audited database text parser. */
static void
parse_database(XrmDatabase db, const char *__null_terminated data, Bool doall)
{
    parse_database_in(db, data, doall, NULL, 0, NULL);
 }

/* Scans resource-database text with raw pointer advancement, directive and
 * logical-line parsing. */
static void
parse_database_in(XrmDatabase db, const char *data, Bool doall,
                  const char *__null_terminated _Nullable dir,
                  int depth, int *includes)
{__unsafe { 
    const char *__single p = mw_cstr(data);
    int local_includes = 0;

    if (!db || !p)
        return;
    if (!includes)
        includes = &local_includes;

    for (;;) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
            ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
        if (!*p)
            break;
        if (*p == '!') {          /* comment */
            while (*p && *p != '\n')
                ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
            continue;
        }
        if (*p == '#') {          /* directive: only #include is known */
            const char *__single start = mw_cstr(p);
            while (*p && *p != '\n')
                ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
            const char *__single k = mw_cstr(((const char *)mw_forge((( (const char *__unsafe_indexable)(start)) + (1)))));
            while (*k == ' ' || *k == '\t') ({ const char * __mw_old = (k); (k) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(k)) + (1)))); __mw_old; });
            if (strncmp(k, "include", 7) == 0) {
                size_t l = (size_t)(p - start);
                char *__single line = mw_v(malloc(l + 1));
                if (line) {
                    mw_memcpy(line, start, l);
                    ((char *__unsafe_indexable)(line))[l] = 0;
                    include_file(db, line, dir, depth, includes);
                    free(line);
                }
            }
            continue;
        }
        {
            char *__single line = mw_cstr(read_logical_line(&p));
            if (!line)
                break;
            parse_one_line(db, line);
            free(line);
        }
        if (!doall)
            break;
    }
 }}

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
{__unsafe { 
    struct stat st;
    char *__single buf;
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
    buf = (char *)malloc((size_t)st.st_size + 1);
    if (!buf) {
        close(fd);
        return NULL;
    }
    while (rd < (size_t)st.st_size) {
        ssize_t r = read(fd, ((char *)mw_forge((( (char *__unsafe_indexable)(buf)) + (rd)))), (size_t)st.st_size - rd);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            break;
        rd += (size_t)r;
    }
    close(fd);
    ((char *__unsafe_indexable)(buf))[rd] = '\0';
    return buf;
 }}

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
{__unsafe { 
    int n = quark_list_len(names);

    if (!list_return || list_length < 1)
        return False;
    if (!db) {
        ((struct _XrmHashBucketRec ** *__unsafe_indexable)(list_return))[0] = (XrmHashTable)NULL;
        return True;
    }
    if (list_length < 3 + 2 * n)
        return False;
    ((struct _XrmHashBucketRec ** *__unsafe_indexable)(list_return))[0] = (XrmHashTable)(void *)&search_marker;
    ((struct _XrmHashBucketRec ** *__unsafe_indexable)(list_return))[1] = (XrmHashTable)(void *)db;
    ((struct _XrmHashBucketRec ** *__unsafe_indexable)(list_return))[2] = __unsafe_forge_single(XrmHashTable, (void *)(uintptr_t)n);
    for (int i = 0; i < n; i++) {
        ((struct _XrmHashBucketRec ** *__unsafe_indexable)(list_return))[3 + i] = __unsafe_forge_single(XrmHashTable, (void *)(uintptr_t)((int *__unsafe_indexable)(names))[i]);
        ((struct _XrmHashBucketRec ** *__unsafe_indexable)(list_return))[3 + n + i] =
            __unsafe_forge_single(XrmHashTable, (void *)(uintptr_t)(classes ? ((int *__unsafe_indexable)(classes))[i] : NULLQUARK));
    }
    return True;
 }}

/* Decodes the libX11 search-list pointer/word layout and builds raw quark
 * query arrays. */
Bool
XrmQGetSearchResource(XrmHashTable *searchList, XrmName name, XrmClass class,
                      XrmRepresentation *pType, XrmValue *pValue)
{__unsafe { 
    if (!searchList || ((struct _XrmHashBucketRec ** *__unsafe_indexable)(searchList))[0] != (XrmHashTable)(void *)&search_marker) {
        if (pType)
            *pType = NULLQUARK;
        if (pValue) {
            pValue->addr = (XPointer)NULL;
            pValue->size = 0;
        }
        return False;
    }
    XrmDatabase db = (XrmDatabase)(void *)((struct _XrmHashBucketRec ** *__unsafe_indexable)(searchList))[1];
    int n = (int)(intptr_t)((struct _XrmHashBucketRec ** *__unsafe_indexable)(searchList))[2];
    XrmQuark nstack[32], cstack[32];
    XrmQuark *__single qn = ((XrmQuark *__single)(nstack)), *qc = cstack;
    if (n + 2 > 32) {
        qn = malloc((size_t)(n + 2) * sizeof *qn);
        qc = malloc((size_t)(n + 2) * sizeof *qc);
        if (!qn || !qc) {
            free(qn); free(qc);
            if (pType) *pType = NULLQUARK;
            if (pValue) { pValue->addr = NULL; pValue->size = 0; }
            return False;
        }
    }
    for (int i = 0; i < n; i++) {
        ((XrmQuark *__unsafe_indexable)(qn))[i] = (XrmQuark)(intptr_t)((struct _XrmHashBucketRec ** *__unsafe_indexable)(searchList))[3 + i];
        ((XrmQuark *__unsafe_indexable)(qc))[i] = (XrmQuark)(intptr_t)((struct _XrmHashBucketRec ** *__unsafe_indexable)(searchList))[3 + n + i];
    }
    ((XrmQuark *__unsafe_indexable)(qn))[n] = name;  ((XrmQuark *__unsafe_indexable)(qc))[n] = class;
    ((XrmQuark *__unsafe_indexable)(qn))[n + 1] = NULLQUARK; ((XrmQuark *__unsafe_indexable)(qc))[n + 1] = NULLQUARK;
    Bool result = XrmQGetResource(db, qn, qc, pType, pValue);
    if (qn != nstack) { free(qn); free(qc); }
    return result;
 }}

/* =========================================================== enumeration */

typedef Bool (*XrmEnumProc)(XrmDatabase *, XrmBindingList, XrmQuarkList,
                            XrmRepresentation *, XrmValue *, XPointer);

/* Match a name/class prefix against the start of an entry.  Returns True when
 * the prefix is consumed and the residual length satisfies the mode. */
/* Recursive enumeration-prefix matcher indexing raw quark/binding arrays. */
static Bool
enum_match_rec(const RmEntry *e, int ei, int qi, XrmQuarkList names,
               XrmQuarkList classes, int m, int mode, int *remaining)
{__unsafe { 
    XrmQuark v;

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

    v = ((XrmQuark *__unsafe_indexable)(e->quarks))[ei];
    if (((XrmBinding *__unsafe_indexable)(e->bindings))[ei] == XrmBindTightly) {
        if (match_rank(v, ((int *__unsafe_indexable)(names))[qi], ((int *__unsafe_indexable)(classes))[qi], True) < 0)
            return False;
        return enum_match_rec(e, ei + 1, qi + 1, names, classes, m, mode,
                              remaining);
    } else {
        int j;
        for (j = qi; j < m; j++) {
            if (match_rank(v, ((int *__unsafe_indexable)(names))[j], ((int *__unsafe_indexable)(classes))[j], False) < 0)
                continue;
            if (enum_match_rec(e, ei + 1, j + 1, names, classes, m, mode,
                               remaining))
                return True;
        }
        return False;
    }
 }}

/* Walks database entries and invokes the caller callback with raw copied
 * binding/quark arrays. */
Bool
XrmEnumerateDatabase(XrmDatabase db, XrmNameList name_prefix,
                     XrmClassList class_prefix, int mode, XrmEnumProc proc,
                     XPointer closure)
{__unsafe { 
    int m;
    RmEntry *__single e;

    if (!db || !proc)
        return False;
    xrm_init_once();

    m = quark_list_len(name_prefix);
    if (!class_prefix && m > 0) class_prefix = name_prefix;
    for (e = db->entries; e; e = e->next) {
        int remaining = 0;
        XrmBinding *__single bindings;
        XrmQuark *__single quarks;
        XrmValue v;
        XrmRepresentation t;
        Bool stop;

        if (!enum_match_rec(e, 0, 0, name_prefix, class_prefix, m, mode,
                            &remaining))
            continue;

        bindings = (XrmBinding *)malloc((size_t)(e->n + 1) *
                                        sizeof(XrmBinding));
        quarks = (XrmQuark *)malloc((size_t)(e->n + 1) * sizeof(XrmQuark));
        if (!bindings || !quarks) {
            free(bindings);
            free(quarks);
            continue;
        }
        mw_memcpy(bindings, e->bindings, (size_t)e->n * sizeof(XrmBinding));
        mw_memcpy(quarks, e->quarks, (size_t)e->n * sizeof(XrmQuark));
        ((XrmBinding *__unsafe_indexable)(bindings))[e->n] = XrmBindTightly;
        ((XrmQuark *__unsafe_indexable)(quarks))[e->n] = NULLQUARK;

        v.addr = (XPointer)e->value;
        v.size = e->size;
        t = e->type;
        stop = (*proc)(&db, bindings, quarks, &t, &v, closure);

        free(bindings);
        free(quarks);
        if (stop)
            return True;
    }
    return False;
 }}

/* ========================================================== file writing */

/* Walks raw binding/quark arrays while printing resource names. */
static void
dump_binding_quarks(FILE *f, XrmBindingList bindings, XrmQuarkList quarks)

{__unsafe { 
    Bool seen = False;
    for (; *quarks;
         bindings = (XrmBinding *)mw_forge((( (XrmBinding *__unsafe_indexable)(bindings)) + (1))),
         quarks = (XrmQuark *)mw_forge((( (XrmQuark *__unsafe_indexable)(quarks)) + (1)))) {
        if (*bindings == XrmBindLoosely)
            fputc('*', f);
        else if (seen)
            fputc('.', f);
        seen = True;
        fputs(XrmQuarkToString(*quarks), f);
    }
 }}

/* Walks the raw value byte buffer through its legacy addr/size pair. */
static void
dump_value(FILE *f, XrmRepresentation type, XrmValue *value)
{__unsafe { 
    unsigned int i = value->size;
    const unsigned char *__single s = ((const unsigned char *__single)((const unsigned char *)value->addr));

    if (!s)
        i = 0;
    if (type == quark_String) {
        if (i)
            i--;                  /* drop the trailing NUL */
    }
    if (i && (*s == ' ' || *s == '\t'))
        fputc('\\', f);           /* preserve leading whitespace */
    while (i--) {
        unsigned char c = *({ const unsigned char *__mw_old = (s); (s) = ((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(s)) + (1)))); __mw_old; });
        if (c == '\n')
            fputs("\\n", f);
        else if (c == '\\')
            fputs("\\\\", f);
        else if ((c < ' ' && c != '\t') || (c >= 0x7f && c < 0xa0))
            fprintf(f, "\\%03o", c);
        else
            fputc(c, f);
    }
 }}

/* Enumeration callback invoking the raw value/name dump helpers. */
static Bool
dump_proc(XrmDatabase *db, XrmBindingList bindings, XrmQuarkList quarks,
          XrmRepresentation *type, XrmValue *value, XPointer closure)
{__unsafe { 
    FILE *__single f = ((FILE *__single)((FILE *)closure));

    (void)db;
    dump_binding_quarks(f, bindings, quarks);
    if (*type == quark_String)
        fputs(":\t", f);
    else
        fprintf(f, "=%s:\t", XrmQuarkToString(*type));
    dump_value(f, *type, value);
    fputc('\n', f);
    return ferror(f) != 0;
 }}

/* Opens the output file and enumerates raw entries through dump_proc. */
void
XrmPutFileDatabase(XrmDatabase db, const char *fileName)
{__unsafe { 
    FILE *__single f;
    XrmQuark empty = NULLQUARK;

    if (!db || !fileName)
        return;
    f = fopen(fileName, "w");
    if (!f)
        return;
    xrm_init_once();
    XrmEnumerateDatabase(db, &empty, &empty, XrmEnumAllLevels, dump_proc,
                         (XPointer)f);
    fclose(f);
 }}
/* ========================================================= display hooks */

/* Access the Xlib display's private resource-database slot through the legacy
 * _XPrivDisplay ABI; the public Display type is opaque here. */
__unsafe static XrmDatabase *xrm_db_slot(Display *display)
{
    return &((_XPrivDisplay)display)->db;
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

/* Builds raw prefix + specifier binding/quark arrays for command options. */
static void
put_command_resource(XrmDatabase *pdb, XrmQuark prefix, const char *specifier,
                     const char *value)
{__unsafe { 
    size_t cap = strlen(specifier ? specifier : "") + 3;
    XrmBinding *__single bindings = ((XrmBinding *__single)((XrmBinding *)malloc(cap * sizeof(XrmBinding))));
    XrmQuark *__single quarks = ((XrmQuark *__single)((XrmQuark *)malloc(cap * sizeof(XrmQuark))));

    if (!bindings || !quarks) {
        free(bindings);
        free(quarks);
        return;
    }
    ((XrmBinding *__unsafe_indexable)(bindings))[0] = XrmBindTightly;
    ((XrmQuark *__unsafe_indexable)(quarks))[0] = prefix;
    XrmStringToBindingQuarkList(specifier ? specifier : "", ((XrmBinding *)mw_forge((( (XrmBinding *__unsafe_indexable)(bindings)) + (1)))),
                                ((XrmQuark *)mw_forge((( (XrmQuark *__unsafe_indexable)(quarks)) + (1)))));
    XrmQPutStringResource(pdb, bindings, quarks, value ? value : "");
    free(bindings);
    free(quarks);
 }}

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
