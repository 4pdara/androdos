#pragma once
#include <sys/types.h>
/* Port view for owner identity only; not Android pthread_internal_t/TCB. */
struct pthread_internal_t { pid_t tid; int error; };
__attribute__((visibility("hidden"))) pthread_internal_t* __get_thread();
extern "C" int android_get_application_target_sdk_version(void);
__attribute__((noreturn, visibility("hidden"))) int androdos_trace_format(char*, size_t, const char*, ...);

__attribute__((visibility("hidden"))) void pthread_key_clean_all(void);
