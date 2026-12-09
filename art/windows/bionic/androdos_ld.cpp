// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// A4 (art/windows/NDK-HOST.md, "Original libc.so: initialization"): the
// dynamic linker's private interface that the original bionic libc.so and
// libdl.so expect from ld-android.so (on Android the linker provides these
// symbols itself), for app processes on Windows.
//
// This is ELF code: scripts/bionic-libc-build.py compiles it with the NDK's
// clang against the pinned bionic private headers (the include directories
// and flags of libc_bionic), so libc_shared_globals, StaticTlsLayout,
// bionic_tcb, bionic_tls and pthread_internal_t have libc's own layout by
// construction. It is linked with no DT_NEEDED and no C library: everything
// the platform must do (memory, the thread pointer, dlopen) it asks of the
// AndroDos loader through the host table androdos_bionic_init() receives
// (art/windows/java/bionic_runtime.cpp). Every call is System V.
//
// What it sets up is what bionic's linker sets up for a process whose
// executable has no PT_TLS (linker_main.cpp, linker_tls.cpp,
// __libc_init_main_thread.cpp): the auxiliary vector, progname and environ,
// the static TLS layout (bionic_tcb, then bionic_tls), and for each thread
// that runs ELF code without having been created by libc's pthread_create
// (Java threads, the loading thread) its TCB, bionic_tls and
// pthread_internal_t, as __libc_init_main_thread_* and __init_tcb do.
#define STATIC_TLS_LAYOUT_TEST 1  // fill StaticTlsLayout's fields as its methods would
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <stddef.h>
#include <stdint.h>
#include <android/dlext.h>
#include "private/bionic_elf_tls.h"
#include "private/bionic_globals.h"
#include "private/bionic_tls.h"
#include "bionic/pthread_internal.h"

#define EXPORT extern "C" __attribute__((visibility("default")))

struct AndroDosBionicHost {
    uint32_t version;
    uint32_t size;
    void* (*map)(size_t size);                      // zeroed read-write pages
    void (*set_thread_pointer)(void* tp);
    int (*gettid)();
    int (*getpid)();
    void (*log)(const char* message);
    void (*fatal)(const char* message);              // does not return
    void* (*dlopen)(const char* name, int flags, const void* caller);
    void* (*dlsym)(void* handle, const char* symbol, const char* version, const void* caller);
    int (*dlclose)(void* handle);
    char* (*dlerror)();
    int (*dladdr)(const void* address, Dl_info* info);
    int (*dl_iterate_phdr)(int (*callback)(dl_phdr_info*, size_t, void*), void* data);
    const char* progname;
    char** environ;
    const uint8_t* random16;
    uint32_t uid, gid;
    int target_sdk_version;
};
static constexpr uint32_t kHostVersion = 1;

// The compiler may emit these for struct copies and zeroing; there is no C library here.
extern "C" __attribute__((visibility("hidden"))) void* memset(void* d, int c, size_t n) {
    auto* p = static_cast<volatile unsigned char*>(d);
    for (size_t i = 0; i < n; ++i) p[i] = static_cast<unsigned char>(c);
    return d;
}
extern "C" __attribute__((visibility("hidden"))) void* memcpy(void* d, const void* s, size_t n) {
    auto* p = static_cast<volatile unsigned char*>(d);
    auto* q = static_cast<const unsigned char*>(s);
    for (size_t i = 0; i < n; ++i) p[i] = q[i];
    return d;
}

namespace {
libc_shared_globals g_globals;  // constant-initialized (constexpr constructors)
const AndroDosBionicHost* g_host;
ElfW(auxv_t) g_auxv[20];
uint8_t g_random[16];
uintptr_t g_stack_guard;
int g_target_sdk;
bool g_main_attached;
char g_platform[] = "x86_64";
char g_execfn[] = "/system/bin/app_process64";

__attribute__((noreturn)) void fatal(const char* message) {
    g_host->fatal(message);
    __builtin_trap();
}
size_t align_up(size_t v, size_t a) { return (v + a - 1) & ~(a - 1); }
// StaticTlsLayout::reserve() for a type: align the cursor, take the bytes.
template <typename T> size_t reserve(StaticTlsLayout& l) {
    l.cursor_ = align_up(l.cursor_, alignof(T));
    if (alignof(T) > l.align_) l.align_ = alignof(T);
    const size_t at = l.cursor_;
    l.cursor_ += sizeof(T);
    return at;
}
}  // namespace

// ------------------------------------------------------------ AndroDos entry points
EXPORT int androdos_bionic_init(const AndroDosBionicHost* host) {
    if (!host || host->version != kHostVersion || host->size != sizeof(AndroDosBionicHost)) return -1;
    g_host = host;
    g_target_sdk = host->target_sdk_version;
    for (int i = 0; i < 16; ++i) g_random[i] = host->random16[i];
    memcpy(&g_stack_guard, g_random, sizeof(g_stack_guard));
    // The kernel's auxiliary vector as bionic reads it (getauxval): no vDSO (AT_SYSINFO_EHDR
    // absent, so clock_gettime is a system call), no executable program headers.
    int n = 0;
    auto add = [&](unsigned long type, unsigned long value) { g_auxv[n].a_type = type; g_auxv[n].a_un.a_val = value; ++n; };
    add(AT_PAGESZ, 4096);
    add(AT_CLKTCK, 100);
    add(AT_UID, host->uid); add(AT_EUID, host->uid); add(AT_GID, host->gid); add(AT_EGID, host->gid);
    add(AT_SECURE, 0);
    add(AT_RANDOM, reinterpret_cast<uintptr_t>(g_random));
    add(AT_HWCAP, 0); add(AT_HWCAP2, 0);
    add(AT_PLATFORM, reinterpret_cast<uintptr_t>(g_platform));
    add(AT_EXECFN, reinterpret_cast<uintptr_t>(g_execfn));
    add(AT_MINSIGSTKSZ, 2048);
    add(AT_NULL, 0);
    g_globals.auxv = g_auxv;
    g_globals.init_progname = host->progname;
    g_globals.init_environ = host->environ;
    // linker_setup_exe_static_tls (an executable without PT_TLS), then linker_finalize_static_tls.
    StaticTlsLayout& layout = g_globals.static_tls_layout;
    layout.offset_bionic_tcb_ = reserve<bionic_tcb>(layout);
    layout.offset_bionic_tls_ = reserve<bionic_tls>(layout);
    layout.cursor_ = align_up(layout.cursor_, layout.align_);
    g_globals.tls_modules.static_module_count = g_globals.tls_modules.module_count;
    return 0;
}

// A thread that runs ELF code without libc's pthread_create (the loading thread, Java
// threads): its static TLS block (bionic_tcb and bionic_tls at the layout's offsets) and its
// pthread_internal_t, initialized as __init_tcb, __init_tcb_dtv, __init_tcb_stack_guard and
// __init_bionic_tls_ptrs do; the first one is libc's main thread (libc adds it to its thread
// list in __libc_init_common). Returns the thread pointer (&tcb->tls_slot(0)).
EXPORT void* androdos_bionic_attach_thread(uintptr_t stack_low, uintptr_t stack_high) {
    const StaticTlsLayout& layout = g_globals.static_tls_layout;
    const size_t thread_offset = align_up(layout.size(), alignof(pthread_internal_t));
    char* block = static_cast<char*>(g_host->map(thread_offset + sizeof(pthread_internal_t)));
    if (!block) fatal("cannot allocate a thread's bionic TLS");
    auto* tcb = reinterpret_cast<bionic_tcb*>(block + layout.offset_bionic_tcb());
    auto* tls = reinterpret_cast<bionic_tls*>(block + layout.offset_bionic_tls());
    auto* thread = reinterpret_cast<pthread_internal_t*>(block + thread_offset);
    tcb->tls_slot(TLS_SLOT_SELF) = &tcb->tls_slot(TLS_SLOT_SELF);
    tcb->tls_slot(TLS_SLOT_THREAD_ID) = thread;
    static const TlsDtv zero_dtv = {};
    __set_tcb_dtv(tcb, const_cast<TlsDtv*>(&zero_dtv));
    tcb->tls_slot(TLS_SLOT_STACK_GUARD) = reinterpret_cast<void*>(g_stack_guard);
    thread->bionic_tcb = tcb;
    thread->bionic_tls = tls;
    tcb->tls_slot(TLS_SLOT_BIONIC_TLS) = tls;
    thread->tid = g_host->gettid();
    thread->set_cached_pid(g_host->getpid());
    // pthread_attr_init's defaults with the thread's actual stack; the main thread is
    // joinable as in bionic, the others are detached (nothing can join a Java thread).
    const bool main = !g_main_attached;
    g_main_attached = true;
    thread->attr.flags = main ? 0 : PTHREAD_ATTR_FLAG_DETACHED;
    thread->attr.stack_base = reinterpret_cast<void*>(stack_low);
    thread->attr.stack_size = stack_high - stack_low;
    thread->attr.guard_size = 0;
    thread->attr.sched_policy = SCHED_NORMAL;
    thread->attr.sched_priority = 0;
    atomic_store_explicit(&thread->join_state, main ? THREAD_NOT_JOINED : THREAD_DETACHED, memory_order_relaxed);
    thread->stack_top = stack_high;
    g_host->set_thread_pointer(&tcb->tls_slot(TLS_SLOT_SELF));
    return &tcb->tls_slot(TLS_SLOT_SELF);
}

EXPORT uintptr_t androdos_bionic_stack_guard() { return g_stack_guard; }

// An app library with a PT_TLS segment (ELF TLS, native-gaps item 5): registered as a dynamic
// TLS module the way bionic's linker registers a dlopened library (linker_tls.cpp,
// register_tls_module with static_offset SIZE_MAX), so libc's own __tls_get_addr allocates and
// initializes each thread's block on first use and frees it at thread exit. The table lock is
// libc's pthread_rwlock (the loader passes libc.so's functions). Returns the module ID.
namespace {
size_t g_module_capacity;
}
EXPORT size_t androdos_bionic_register_tls(const void* init_ptr, size_t init_size, size_t size, size_t align,
                                           int (*wrlock)(pthread_rwlock_t*), int (*unlock)(pthread_rwlock_t*)) {
    TlsModules& modules = g_globals.tls_modules;
    wrlock(&modules.rwlock);
    const size_t index = modules.module_count;
    if (index == g_module_capacity) {
        // A larger table; the old one is kept (readers hold the lock, and it is small).
        const size_t capacity = g_module_capacity ? g_module_capacity * 2 : 16;
        auto* table = static_cast<TlsModule*>(g_host->map(capacity * sizeof(TlsModule)));
        if (!table) fatal("cannot allocate the TLS module table");
        for (size_t i = 0; i < index; ++i) memcpy(&table[i], &modules.module_table[i], sizeof(TlsModule));
        modules.module_table = table;
        g_module_capacity = capacity;
    }
    TlsModule& module = modules.module_table[index];
    module.segment.aligned_size.size = size;
    module.segment.aligned_size.align.value = align ? align : 1;
    module.segment.aligned_size.align.skew = 0;
    module.segment.init_ptr = init_ptr ? init_ptr : "";
    module.segment.init_size = init_size;
    module.static_offset = SIZE_MAX;
    module.soinfo_ptr = nullptr;
    const size_t generation = ++modules.generation;
    module.first_generation = generation;
    modules.module_count = index + 1;
    if (modules.generation_libc_so != nullptr) *modules.generation_libc_so = generation;
    unlock(&modules.rwlock);
    return index + 1;
}

// ------------------------------------------------------------ ld-android.so's interface
EXPORT libc_shared_globals* __loader_shared_globals() { return &g_globals; }
EXPORT void* __loader_dlopen(const char* filename, int flags, const void* caller_addr) {
    return g_host->dlopen(filename, flags, caller_addr);
}
EXPORT void* __loader_android_dlopen_ext(const char* filename, int flags, const android_dlextinfo* extinfo,
                                         const void* caller_addr) {
    if (extinfo && extinfo->flags) g_host->log("android_dlopen_ext: extinfo flags are not supported; opening as dlopen");
    return g_host->dlopen(filename, flags, caller_addr);
}
EXPORT void* __loader_dlsym(void* handle, const char* symbol, const void* caller_addr) {
    return g_host->dlsym(handle, symbol, nullptr, caller_addr);
}
EXPORT void* __loader_dlvsym(void* handle, const char* symbol, const char* version, const void* caller_addr) {
    return g_host->dlsym(handle, symbol, version, caller_addr);
}
EXPORT int __loader_dlclose(void* handle) { return g_host->dlclose(handle); }
EXPORT char* __loader_dlerror() { return g_host->dlerror(); }
EXPORT int __loader_dladdr(const void* addr, Dl_info* info) { return g_host->dladdr(addr, info); }
EXPORT int __loader_dl_iterate_phdr(int (*cb)(dl_phdr_info*, size_t, void*), void* data) {
    return g_host->dl_iterate_phdr(cb, data);
}
EXPORT int __loader_android_get_application_target_sdk_version() { return g_target_sdk; }
EXPORT void __loader_android_set_application_target_sdk_version(int target) {
    g_target_sdk = target;
    if (g_globals.set_target_sdk_version_hook) g_globals.set_target_sdk_version_hook(target);
}
EXPORT void __loader_android_get_LD_LIBRARY_PATH(char* buffer, size_t buffer_size) {
    if (buffer && buffer_size) buffer[0] = '\0';
}
EXPORT void __loader_android_update_LD_LIBRARY_PATH(const char*) {
    g_host->log("android_update_LD_LIBRARY_PATH is not supported (ignored)");
}
// Libraries stay loaded for the life of the process, so thread-local destructors need no
// reference on their library.
EXPORT void __loader_add_thread_local_dtor(void*) {}
EXPORT void __loader_remove_thread_local_dtor(void*) {}
EXPORT android_namespace_t* __loader_android_get_exported_namespace(const char*) { return nullptr; }
EXPORT bool __loader_android_handle_signal(int, siginfo_t*, void*) { return false; }
EXPORT void __loader_android_set_16kb_appcompat_mode(bool) {}
EXPORT void rtld_db_dlactivity() {}
// Linker namespaces and CFI: never silently: the process stops naming the function.
EXPORT android_namespace_t* __loader_android_create_namespace(const char*, const char*, const char*, uint64_t,
                                                              const char*, android_namespace_t*, const void*) {
    fatal("android_create_namespace is not supported");
}
EXPORT bool __loader_android_init_anonymous_namespace(const char*, const char*) {
    fatal("android_init_anonymous_namespace is not supported");
}
EXPORT bool __loader_android_link_namespaces(android_namespace_t*, android_namespace_t*, const char*) {
    fatal("android_link_namespaces is not supported");
}
EXPORT bool __loader_android_link_namespaces_all_libs(android_namespace_t*, android_namespace_t*) {
    fatal("android_link_namespaces_all_libs is not supported");
}
EXPORT void __loader_android_dlwarning(void*, void (*)(void*, const char*)) {}
EXPORT void __loader_cfi_fail(uint64_t, void*, void*, void*) { fatal("CFI check failed (__loader_cfi_fail)"); }
