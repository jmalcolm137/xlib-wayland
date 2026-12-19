/* Safe C contracts for epoll helpers used by checked code. */
#include_next <sys/epoll.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int epoll_create1(int flags);
int epoll_ctl(int epfd, int op, int fd, struct epoll_event *_Nullable event);
int epoll_wait(int epfd,
               struct epoll_event *__counted_by(maxevents) events,
               int maxevents, int timeout);
#endif
