/* Safe C contracts for socket address binding used by checked code. */
#include_next <sys/socket.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int bind(int sockfd, const struct sockaddr *__sized_by(addrlen) addr _Noescape,
         socklen_t addrlen);
int getsockopt(int sockfd, int level, int optname, void *optval _Noescape,
               socklen_t *optlen);
#endif
