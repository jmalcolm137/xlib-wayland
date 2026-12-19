/* Safe C contracts for the process environment vector.
 *
 * The system header only says `char **environ`; Safe C cannot tell that the
 * pointer array is NULL-terminated and that every entry is a NUL-terminated
 * string.  Both attributes are true of POSIX's environ, so checked code can
 * walk and pass it without casting. */
#include_next <unistd.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
extern char *__null_terminated *__null_terminated environ;
#endif
