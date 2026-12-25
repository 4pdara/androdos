// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// A4 (art/windows/NDK-HOST.md, "Original libc.so"): the process side of the
// original bionic libc.so on Windows: the thread pointer in a TEB slot, the
// Linux system call layer, threads created through clone, and the host the
// loader glue (art/windows/bionic/androdos_ld.cpp) calls. The ELF loader
// (app_native.cpp) uses this interface; everything here runs in the app's
// AppContainer process, next to the app's own native code.
#pragma once
#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

// 1: ads are blocked in this app and the host is an ad server's (art/windows/ads/ad_names.cpp).
extern "C" int AndroDosArtVmAdName(const wchar_t* name,size_t length) noexcept;
// 1: that, or a site of a kind that the user has blocked; and the name to look up for safe search, or null (art/windows/sites/site_names.hpp).
extern "C" int AndroDosArtVmRefusedName(const wchar_t* name,size_t length) noexcept;
extern "C" const wchar_t* AndroDosArtVmSafeName(const wchar_t* name,size_t length) noexcept;
namespace adr_bionic {

#define ADR_SYSV __attribute__((sysv_abi))
// bionic's android_dlextinfo (<android/dlext.h>), as the app gives it to android_dlopen_ext.
struct DlextInfo {uint64_t flags;void* reserved_addr;size_t reserved_size;int relro_fd,library_fd;int64_t library_fd_offset;void* library_namespace;};
// What the loader provides to the runtime (dlopen and friends for libdl.so), System V: the
// glue calls them directly.
struct LoaderHooks {
    void* (ADR_SYSV* dlopen)(const char* name,int flags,const void* caller);
    void* (ADR_SYSV* dlsym)(void* handle,const char* symbol,const char* version,const void* caller);
    int (ADR_SYSV* dlclose)(void* handle);
    char* (ADR_SYSV* dlerror)();
    int (ADR_SYSV* dladdr)(const void* address,void* info);
    int (ADR_SYSV* dl_iterate_phdr)(void* callback,void* data);
    void* (ADR_SYSV* dlopen_ext)(const char* name,int flags,const DlextInfo* info,const void* caller);
    // 32-bit ARM code: the unwind table of the library that holds pc, and its number of entries.
    uint32_t (*find_exidx)(uint32_t pc,int32_t* count);
};

// Process setup for the original libc (TEB slots, the safety-net handler). Once per process.
bool initialize(std::string& error);
// TEB offsets (from %gs) of the thread pointer slot and of libc.so's TLS block slot.
uint32_t thread_pointer_teb_offset();
uint32_t libc_tls_teb_offset();
// libc.so's PT_TLS image (at most 8 bytes: one TEB slot); copied into every thread's slot.
bool set_libc_tls(const void* image,size_t filesz,size_t memsz,std::string& error);
// The glue was loaded: its init and attach entry points (System V).
bool start_glue(void* init,void* attach,const LoaderHooks& hooks,std::string& error);
bool glue_started();
// libc.so's functions for its own threads were given to the glue: java_thread_ends may use `end`
// (androdos_bionic_end_thread).
void set_thread_end_glue(uint64_t end);
// At the end of a Java thread, on it (art::windows::SetThreadEndHook): what pthread_exit does, for a
// thread that ensure_thread gave to libc.
void java_thread_ends();
// Attaches the calling thread (TCB, bionic_tls, pthread_internal_t) if it has no thread pointer yet.
void ensure_thread();
// The assembler entry every syscall stub calls (System V context, number in eax).
void* syscall_entry();
// Executable ranges of rewritten ELF code (the safety net only restores the FS base there).
void register_code(uintptr_t start,uintptr_t end);
// The executable segments of a loaded library, for a library that writes its own code: release gives
// back the bytes the loader rewrote in a range, claim rewrites the code that is there now (false:
// it cannot be made safe to run). Both get writable pages and run under one lock.
struct CodeHooks {void (*release)(void* library,uintptr_t from,uintptr_t to);bool (*claim)(void* library,uintptr_t from,uintptr_t to);};
void set_code_hooks(const CodeHooks& hooks);
// Called at the end of each thread the app's native code made, on that thread, after bionic ran its
// destructors: what is still attached to Java is detached then.
void set_thread_end(void (*end)());
void register_code_image(uintptr_t start,uintptr_t end,void* library);
// The whole image of a loaded library, a reservation of the loader's: mmap with MAP_FIXED may
// replace its pages, as a library packed with UPX does with its own.
void register_library(uintptr_t start,uintptr_t end);
// The netd DNS proxy client (libnetd_client.so's dnsOpenProxy, which the loader gives libc): a
// descriptor of the app's native code connected to the in-process proxy, or -1.
int dns_open_proxy();
// A descriptor of the app's native code that the engine answers later, from any thread (the
// resolver's android_res_nsend): `end` is the engine's side; answer() writes and ends the stream.
int64_t open_answer(std::shared_ptr<void>& end);
void answer(const std::shared_ptr<void>& end,const std::string& bytes);
// Memory files of the app's native code (ASharedMemory): a new one, or one over the file of a
// handle, which it takes; the size; and the protections a mapping may still have. -errno.
int64_t memory_create(uint64_t size);
int64_t memory_adopt(HANDLE handle,int allowed);
int64_t memory_size(int fd);
int memory_protect(int fd,int prot);
// A new handle to the open file behind a descriptor of the app's native code (the position is
// shared, as by dup), or null for anything but a file.
HANDLE file_handle(int fd);
// A Linux system call made by the engine (the same dispatcher, no signal delivery): the result
// or -errno. The native Looper (app_native.cpp) makes its epoll, eventfd and descriptor calls so.
int64_t host_syscall(int64_t nr,int64_t a1=0,int64_t a2=0,int64_t a3=0,int64_t a4=0,int64_t a5=0,int64_t a6=0);
// Adds (or removes) a Windows event that is set on every readiness change of the descriptors.
void watch_readiness(HANDLE event,bool add);
// Counters for the load log.
uint64_t fs_restores();
// One log line (a newline is added) written to stderr with a single write, so a
// line other threads print at the same time (Java's System.err) cannot split it.
void log_line(const char* format,...) __attribute__((format(printf,1,2)));
[[noreturn]] void fatal(const char* message);  // the process ends (134)

}  // namespace adr_bionic
