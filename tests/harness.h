/* harness.h — the shared test harness: checks reported as TAP, so meson
 * (protocol: 'tap') counts each check and names the ones that failed.
 *
 *   CHECK(cond)       one TAP test point
 *   NOTE(fmt, ...)    a TAP diagnostic line ("# ...")
 *   SKIP_ALL(fmt, ...) skip the whole program: "1..0 # SKIP", exit 0 -- or a
 *                     failure under MW_TEST_REQUIRE_DISPLAY, which
 *                     tests/with-compositor.sh sets when a compositor is
 *                     guaranteed
 *   return mw_test_done();   at the end of main: prints the plan, returns the
 *                     exit status
 *
 * Only stdout carries TAP; programs print anything else to stderr or through
 * NOTE.  A program that is not run under meson reads the same way to a human. */
#ifndef MW_TEST_HARNESS_H
#define MW_TEST_HARNESS_H

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *_Unchecked _Nullable name;
    char       *_Unchecked _Nullable prev;
    int         had_prev;
} MwSavedEnv;

/* Save the previous environment value before changing it; callers restore
 * around tests. */
static inline void mw_env_set(MwSavedEnv *s, const char *__null_terminated name,
                              const char *__null_terminated _Noescape val)
{
    s->name = name;
    char *__null_terminated _Nullable prev = mw_env_update(name, val, 1);
    s->had_prev = prev != NULL;
    s->prev = prev ? MW_FORGE_PTR(char *, prev) : NULL;
}

static inline void mw_env_restore(MwSavedEnv *s)
{
    if (!s || !s->name) return;
    const char *__null_terminated name =
        MW_FORGE_PTR(const char *__null_terminated, s->name);
    const char *__null_terminated prev = s->prev ?
        MW_FORGE_PTR(const char *__null_terminated, s->prev) : NULL;
    (void)mw_env_update(name, s->had_prev ? prev : NULL, 0);
    free(s->prev);
    s->prev = NULL;
    s->had_prev = 0;
}

static inline const char *__null_terminated _Nullable mw_tmpdir(void)
{
    const char *__null_terminated t = getenv("TMPDIR");
    return (t && *t) ? t : "/tmp";
 }

static int mw_test_count;
static int failures;

static void mw_test_point(int ok, const char *expr, const char *file, int line)
{

    mw_test_count++;
    if (ok) {
        printf("ok %d - %s\n", mw_test_count, expr);
    } else {
        failures++;
        printf("not ok %d - %s\n# at %s:%d\n", mw_test_count, expr, file, line);
        fprintf(stderr, "FAIL %s:%d: %s\n", file, line, expr);
    }
    fflush(stdout);
 }

#define CHECK(cond) mw_test_point((cond) != 0, #cond, __FILE__, __LINE__)

static void NOTE(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void NOTE(const char *fmt, ...)
{

    va_list ap;
    va_start(ap, fmt);
    fputs("# ", stdout);
    vprintf(fmt, ap);
    fputc('\n', stdout);
    va_end(ap);
    fflush(stdout);
 }

static int SKIP_ALL(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int SKIP_ALL(const char *fmt, ...)
{

    va_list ap;
    char why[256];
    va_start(ap, fmt);
    vsnprintf(why, sizeof why, fmt, ap);
    va_end(ap);
    if (mw_getenv("MW_TEST_REQUIRE_DISPLAY")) {
        fprintf(stderr, "FAIL: %s\n", why);
        printf("1..1\nnot ok 1 - %s\n", why);
        exit(1);
    }
    printf("1..0 # SKIP %s\n", why);
    exit(0);
 }

static int mw_test_done(void)
{

    printf("1..%d\n", mw_test_count);
    if (failures)
        fprintf(stderr, "%d of %d checks failed\n", failures, mw_test_count);
    return failures ? 1 : 0;
 }

/* XOpenDisplay failed: the display checks are skipped (a failure under
 * MW_TEST_REQUIRE_DISPLAY).  Returns main's exit status. */
static inline int mw_no_display(void)
{

    if (mw_getenv("MW_TEST_REQUIRE_DISPLAY"))
        mw_test_point(0, "a display is available", __FILE__, __LINE__);
    else if (mw_test_count == 0)
        SKIP_ALL("no display");
    else
        NOTE("no display; the display checks were skipped");
    return mw_test_done();
 }

#endif
