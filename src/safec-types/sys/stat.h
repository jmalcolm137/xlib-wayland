/* Safe C contracts for filesystem helpers used by checked code. */
#include_next <sys/stat.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int mkdir(const char *__null_terminated pathname _Noescape, mode_t mode);
int chmod(const char *__null_terminated pathname _Noescape, mode_t mode);
int mkfifo(const char *__null_terminated pathname _Noescape, mode_t mode);
#endif
