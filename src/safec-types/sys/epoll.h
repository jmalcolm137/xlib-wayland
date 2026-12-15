/* Safe C contracts for epoll_ctl. */
#include_next <sys/epoll.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int epoll_ctl(int epfd, int op, int fd, struct epoll_event *_Nullable event);
#endif
