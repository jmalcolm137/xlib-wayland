/* Safe C contracts for POSIX shared-memory helpers used by checked code. */
#include_next <sys/mman.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int shm_open(const char *__null_terminated name _Noescape, int oflag,
             mode_t mode);
int shm_unlink(const char *__null_terminated name _Noescape);
#endif
