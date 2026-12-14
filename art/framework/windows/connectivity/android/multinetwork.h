// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Windows stand-in for the NDK's <android/multinetwork.h> (libandroid's
// multinetwork API, frameworks/base/native/android/net.c over netd's client on
// a device), as the original framework-connectivity JNI
// (packages/modules/Connectivity framework/jni/android_net_NetworkUtils.cpp)
// uses it. The declarations are the NDK's; the host's answers are in
// connectivity_host.cpp. The original header needs <sys/socket.h> and
// <netdb.h>, which MinGW does not have.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t net_handle_t;
#define NETWORK_UNSPECIFIED ((net_handle_t)0)

// ANDROID_RESOLV_NO_RETRY and the other android_res_nquery flags.
enum ResNsendFlags : uint32_t {
    ANDROID_RESOLV_NO_RETRY = 1 << 0,
    ANDROID_RESOLV_NO_CACHE_STORE = 1 << 1,
    ANDROID_RESOLV_NO_CACHE_LOOKUP = 1 << 2,
};

int android_setsocknetwork(net_handle_t network, int fd);
int android_setprocnetwork(net_handle_t network);
int android_getprocnetwork(net_handle_t* network);
int android_setprocdns(net_handle_t network);
int android_getprocdns(net_handle_t* network);
int android_res_nquery(net_handle_t network, const char* dname, int ns_class, int ns_type, uint32_t flags);
int android_res_nsend(net_handle_t network, const uint8_t* msg, size_t msglen, uint32_t flags);
int android_res_nresult(int fd, int* rcode, uint8_t* answer, size_t anslen);
void android_res_cancel(int nsend_fd);

#ifdef __cplusplus
}
#endif
