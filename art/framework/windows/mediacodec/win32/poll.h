#pragma once
// <poll.h>: C2Fence.cpp polls sync-file and pipe fences. In this process
// buffers carry no kernel fences (no hardware producer), so poll is never
// reached; it fails like an unsupported descriptor if it is.
#include <errno.h>
struct pollfd { int fd; short events; short revents; };
typedef unsigned int nfds_t;
#define POLLIN 0x001
#define POLLPRI 0x002
#define POLLOUT 0x004
#define POLLERR 0x008
#define POLLHUP 0x010
#define POLLNVAL 0x020
struct timespec;
typedef struct { unsigned long sig[1]; } androdos_sigset_t;
static inline int ppoll(struct pollfd* fds, nfds_t count, const struct timespec* timeout, const void* mask) {
    (void)fds; (void)count; (void)timeout; (void)mask; errno = ENOSYS; return -1;
}
static inline int poll(struct pollfd* fds, nfds_t count, int timeout) {
    (void)fds; (void)count; (void)timeout; errno = ENOSYS; return -1;
}
