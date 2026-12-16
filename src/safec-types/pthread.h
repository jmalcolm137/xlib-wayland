/* Safe C contracts for pthread mutex operations used from checked code. */
#include_next <pthread.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int pthread_mutex_lock(pthread_mutex_t *__mutex);
int pthread_mutex_unlock(pthread_mutex_t *__mutex);
int pthread_once(pthread_once_t *once_control, void (*init_routine)(void));
#endif
