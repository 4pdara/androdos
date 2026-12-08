#pragma once
// <pwd.h>: the media units look up a caller's user name for diagnostics.
// Windows accounts are not POSIX users: no entry.
#include <sys/types.h>
struct passwd { char* pw_name; char* pw_passwd; uid_t pw_uid; gid_t pw_gid; char* pw_dir; char* pw_shell; };
static inline struct passwd* getpwuid(uid_t uid) { (void)uid; return 0; }
