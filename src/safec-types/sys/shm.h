/* Safe C contracts for System V shared-memory helpers used by checked code. */
#include_next <sys/shm.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int shmdt(const void *shmaddr);
#endif
