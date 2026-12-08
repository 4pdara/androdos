#pragma once
// bionic's <android/dlext.h>: android_dlopen_ext loads a library into a
// linker namespace. MediaExtractorFactory.cpp loads the extractors of the
// media APEX into its namespace; here they are linked in and resolved by the
// media module table (dlfcn.h, media_modules.cpp).
#include <stdint.h>
#include <stddef.h>
#include <dlfcn.h>
struct android_namespace_t;
enum {
    ANDROID_DLEXT_RESERVED_ADDRESS = 0x1,
    ANDROID_DLEXT_RESERVED_ADDRESS_HINT = 0x2,
    ANDROID_DLEXT_USE_LIBRARY_FD = 0x10,
    ANDROID_DLEXT_USE_NAMESPACE = 0x200,
};
typedef struct {
    uint64_t flags;
    void* reserved_addr;
    size_t reserved_size;
    int relro_fd;
    int library_fd;
    int64_t library_fd_offset;
    struct android_namespace_t* library_namespace;
} android_dlextinfo;
#ifdef __cplusplus
extern "C" {
#endif
void* androdos_media_android_dlopen_ext(const char* name, int flags, const android_dlextinfo* info);
#ifdef __cplusplus
}
#endif
#define android_dlopen_ext androdos_media_android_dlopen_ext
