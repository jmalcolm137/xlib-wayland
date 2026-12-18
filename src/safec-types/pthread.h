/* Safe C contracts for pthread mutex operations used from checked code. */
#include_next <pthread.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int pthread_mutex_lock(pthread_mutex_t *__mutex);
int pthread_mutex_unlock(pthread_mutex_t *__mutex);
int pthread_once(pthread_once_t *once_control, void (*init_routine)(void));
int pthread_create(pthread_t *__restrict newthread,
                   const pthread_attr_t *__restrict _Nullable attr,
                   void *_Nullable (*start_routine)(void *),
                   void *_Unchecked _Nullable arg);
int pthread_join(pthread_t thread, void *_Nullable *_Nullable retval);
#endif
