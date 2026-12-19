/* mw_env.c — checked environment reads and test-only override table.
 *
 * Production environment lookups still go through libc getenv/secure_getenv
 * (Safe C supplies the string contract for both).  Tests cannot portably
 * mutate the process environment without setenv/putenv, whose types-file
 * declarations Safe C refuses, so test executables use this internal
 * override table instead.  The table is hidden, stores only checked strings,
 * and is empty in production and integration programs. */
#include "mw_safe.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#define MW_ENV_OVERRIDE_MAX 64

typedef struct MwEnvOverride {
    char *__null_terminated _Nullable name;
    char *__null_terminated _Nullable value;
} MwEnvOverride;

static MwEnvOverride mw_env_overrides[MW_ENV_OVERRIDE_MAX];
static int mw_env_override_count;
static pthread_mutex_t mw_env_lock = PTHREAD_MUTEX_INITIALIZER;

const char *__null_terminated _Nullable
mw_env_override_lookup(const char *__null_terminated name)
{
    const char *__null_terminated _Nullable found = NULL;
    pthread_mutex_lock(&mw_env_lock);
    for (int i = 0; i < mw_env_override_count; i++) {
        const char *__null_terminated _Nullable n = mw_env_overrides[i].name;
        if (n && strcmp(n, name) == 0) {
            found = mw_env_overrides[i].value;
            break;
        }
    }
    pthread_mutex_unlock(&mw_env_lock);
    return found;
}

const char *__null_terminated _Nullable
mw_getenv(const char *__null_terminated name)
{
    const char *__null_terminated _Nullable ov = mw_env_override_lookup(name);
    if (ov) return ov;
    return getenv(name);
}

static int mw_env_find_locked(const char *__null_terminated name)
{
    for (int i = 0; i < mw_env_override_count; i++) {
        const char *__null_terminated _Nullable n = mw_env_overrides[i].name;
        if (n && strcmp(n, name) == 0) return i;
    }
    return -1;
}

/* Sets an override and returns a copy of the effective previous value
 * (override first, then the real environment), or NULL if unset. */
char *__null_terminated _Nullable
mw_test_env_set(const char *__null_terminated name,
                const char *__null_terminated val)
{
    char *__null_terminated _Nullable prev = NULL;
    char *__null_terminated _Nullable newval = mw_strdup(val);
    if (!newval) return NULL;
    pthread_mutex_lock(&mw_env_lock);
    int idx = mw_env_find_locked(name);
    if (idx >= 0) {
        const char *__null_terminated _Nullable cur = mw_env_overrides[idx].value;
        if (cur) {
            prev = mw_strdup(cur);
        } else {
            const char *__null_terminated _Nullable real = getenv(name);
            if (real) prev = mw_strdup(real);
        }
        /* Keep old override strings allocated so pointers returned by
         * mw_getenv stay valid until process exit; test volume is tiny. */
        mw_env_overrides[idx].value = newval;
    } else if (mw_env_override_count < MW_ENV_OVERRIDE_MAX) {
        const char *__null_terminated _Nullable real = getenv(name);
        if (real) prev = mw_strdup(real);
        char *__null_terminated _Nullable nm = mw_strdup(name);
        if (nm) {
            idx = mw_env_override_count++;
            mw_env_overrides[idx].name = nm;
            mw_env_overrides[idx].value = newval;
        } else {
            free(newval);
            newval = NULL;
        }
    } else {
        free(newval);
        newval = NULL;
    }
    pthread_mutex_unlock(&mw_env_lock);
    return prev;
}

void mw_test_env_restore(const char *__null_terminated name,
                         const char *__null_terminated _Nullable prev)
{
    char *__null_terminated _Nullable newval = prev ? mw_strdup(prev) : NULL;
    pthread_mutex_lock(&mw_env_lock);
    int idx = mw_env_find_locked(name);
    if (idx >= 0) {
        mw_env_overrides[idx].value = newval;
    } else if (newval) {
        if (mw_env_override_count < MW_ENV_OVERRIDE_MAX) {
            char *__null_terminated _Nullable nm = mw_strdup(name);
            if (nm) {
                idx = mw_env_override_count++;
                mw_env_overrides[idx].name = nm;
                mw_env_overrides[idx].value = newval;
            } else {
                free(newval);
            }
        } else {
            free(newval);
        }
    }
    pthread_mutex_unlock(&mw_env_lock);
}
