#pragma once
extern "C" int* __errno(void);
#define errno (*__errno())
#define EPERM 1
#define ESRCH 3
#define EACCES 13
#define EAGAIN 11
#define ENOMEM 12
#define EBUSY 16
#define EINVAL 22
#define EDEADLK 35
#define ENOSYS 38
#define ENOTSUP 95
#define ETIMEDOUT 110
