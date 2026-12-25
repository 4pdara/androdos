#pragma once
// ART-internal queries for the compiled-code test (compiled_test.cpp). This unit
// includes ART's headers; compiled_test.cpp includes Windows headers. Both stay apart.
#include <jni.h>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct AdrMethodCode {
    uint64_t entry;
    int interpreter_bridge, resolution_stub, oat_executable, entry_in_oat, header_matches, optimized;
    uint32_t code_size;
};
// A6 M-b: the boot image the runtime loaded (run-app): its spaces and how many of its
// methods enter compiled code of its oat files.
struct AdrBootImageStatus {
    uint64_t spaces, image_bytes, oat_bytes, methods, compiled_methods;
};
struct AdrStackUse {
    uint64_t protected_begin, protected_bytes, reserved_bytes, lowest_touched;
    uint64_t threads, committed_bytes, guard_bytes;
};

// From now on ART asks AndroDosNativeMethodEntry (app_native.cpp) which code a native method gets.
void AndroDosWatchNativeMethods();
const void* AndroDosNativeMethodEntry(const void* code, const char* shorty, bool critical) noexcept;

bool AndroDosMethodCode(JNIEnv* env, jmethodID method, AdrMethodCode* code);
// Opens an odex through OatFile::Open (not executable); returns true when admitted and
// copies the refusal reason into `error` otherwise.
bool AndroDosOpenOat(const char* odex, const char* dex_location, char* error, size_t error_size);
// Lowest written byte of the calling thread's stack between the protected region and
// the current frame (the protected region is opened briefly to look inside it). With
// `clear`, that range is zeroed afterwards, so a later call sees only newer use.
bool AndroDosStackUse(JNIEnv* env, AdrStackUse* use, bool clear);
// The boot image spaces of the running VM (A6 M-b); false without a runtime.
bool AndroDosBootImageStatus(AdrBootImageStatus* status);

// A6 M-c: what ART's JIT did in this process. `app_*` count methods of the app's
// own class loaders, `boot_*` methods of the boot class path, whose entry point is
// code in the JIT code cache (so calls run it), and those with on-stack-replacement
// code. `report` is ART's own JitCodeCache::Dump; `app_names` up to `max_names` of
// the app's JIT-compiled methods.
struct AdrJitStatus {
    int enabled;
    uint64_t app_methods, boot_methods, app_osr_methods, boot_osr_methods, jni_stubs;
};
bool AndroDosJitStatus(AdrJitStatus* status, std::string* report, std::vector<std::string>* app_names, size_t max_names);
// Test mode (the CI code gate): writes every JIT code body (methods, OSR code and
// JNI stubs) to `path` as "ADRJIT01" then, per body, u32 name length, name, u64
// address, u32 code size and the code. JIT code collection is turned off first so
// that the bodies stay where ART reports them.
bool AndroDosJitCodeDump(const char* path, uint64_t* bodies, uint64_t* bytes);
