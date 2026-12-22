// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The app's AF_UNIX sockets (bionic_runtime.cpp, in AndroDosArtVm.dll) as
// libcore's socket table uses them (owned_sockets.cpp, in libjavacore.so): one
// implementation and one set of names for Java (android.net.LocalSocket, Os)
// and native code. Everything lives in the app's own process: nothing listens
// or connects outside it.
//
// Results are bytes or 0, or -errno (Linux values). Addresses are struct
// sockaddr_un (Linux layout), levels, options, flags and poll bits Linux's.
#pragma once
#include <cstddef>
#include <cstdint>

#define ADR_UNIX_SOCKETS_VERSION 1
struct AdrUnixSockets {
    int32_t version;
    void* (*create)(int type) noexcept;                        // null: no such type
    int64_t (*pair)(int type,void** out) noexcept;             // socketpair
    // Ends every blocked call on the socket; the handle stays valid until release.
    void (*hang_up)(void*) noexcept;
    void (*release)(void*) noexcept;
    int64_t (*bind)(void*,const void* address,uint32_t length) noexcept;
    int64_t (*connect)(void*,const void* address,uint32_t length) noexcept;
    int64_t (*listen)(void*,int backlog) noexcept;
    int64_t (*accept)(void*,void** out) noexcept;
    // fds: descriptor numbers of the caller's own tables sent along (SCM_RIGHTS); they belong to
    // the message from here on, and close_fd closes those nobody receives.
    int64_t (*send)(void*,const void* data,size_t n,int flags,const int* fds,int count,void (*close_fd)(int)) noexcept;
    int64_t (*receive)(void*,void* data,size_t n,int flags,int* fds,int room,int* count,int* out_flags) noexcept;
    int64_t (*shutdown)(void*,int how) noexcept;
    int64_t (*name)(void*,int peer,void* address,uint32_t* length) noexcept;
    int64_t (*get_option)(void*,int level,int name,void* value,uint32_t* length) noexcept;
    int64_t (*set_option)(void*,int level,int name,const void* value,uint32_t length) noexcept;
    void (*set_nonblocking)(void*,int on) noexcept;
    int64_t (*available)(void*) noexcept;                      // FIONREAD
    uint32_t (*events)(void*) noexcept;                        // poll bits now
};
