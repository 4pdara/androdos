#pragma once
// libion (Android's legacy ION allocator library). There is no /dev/ion
// here (C2Store.cpp then chooses the dma-buf heap allocator): ion_open fails
// with ENODEV, so C2AllocatorIon (original) reports C2_NO_INIT if asked.
#include <errno.h>
#include <stddef.h>
#include <linux/ion.h>
typedef int ion_user_handle_t;
#ifdef __cplusplus
extern "C" {
#endif
static inline int ion_open(void) { return -ENODEV; }
static inline int ion_close(int fd) { (void)fd; return -ENODEV; }
static inline int ion_is_legacy(int fd) { (void)fd; return 0; }
static inline int ion_alloc(int fd, size_t len, size_t align, unsigned int heap_mask, unsigned int flags, ion_user_handle_t* handle) {
    (void)fd; (void)len; (void)align; (void)heap_mask; (void)flags; (void)handle; return -ENODEV;
}
static inline int ion_alloc_fd(int fd, size_t len, size_t align, unsigned int heap_mask, unsigned int flags, int* handle_fd) {
    (void)fd; (void)len; (void)align; (void)heap_mask; (void)flags; (void)handle_fd; return -ENODEV;
}
static inline int ion_free(int fd, ion_user_handle_t handle) { (void)fd; (void)handle; return -ENODEV; }
static inline int ion_map(int fd, ion_user_handle_t handle, size_t length, int prot, int flags, off_t offset, unsigned char** ptr, int* map_fd) {
    (void)fd; (void)handle; (void)length; (void)prot; (void)flags; (void)offset; (void)ptr; (void)map_fd; return -ENODEV;
}
static inline int ion_share(int fd, ion_user_handle_t handle, int* share_fd) { (void)fd; (void)handle; (void)share_fd; return -ENODEV; }
static inline int ion_import(int fd, int share_fd, ion_user_handle_t* handle) { (void)fd; (void)share_fd; (void)handle; return -ENODEV; }
#ifdef __cplusplus
}
#endif
