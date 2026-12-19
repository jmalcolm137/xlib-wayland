/* Safe C contracts for posix_spawnp.
 *
 * POSIX declares argv/envp with no Safe C bounds.  Our only caller
 * (mw_posix_spawn_motif in src/xlib/mw_safe.h) builds a fixed seven-entry
 * argv vector (six options plus the terminating NULL) and copies environ
 * into a bounded 1024-entry NULL-terminated envp vector.  Make those
 * invariants checked at the call site rather than using a Safe C escape
 * block around the call. */
#include_next <spawn.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int posix_spawnp(pid_t *pid, const char *__null_terminated file,
                 const posix_spawn_file_actions_t *actions,
                 const posix_spawnattr_t *attrp,
                 char *const argv[__counted_by(7)],
                 char *__null_terminated _Nullable const envp[__counted_by(1024)]);
#endif
