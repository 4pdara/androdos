#include "dlfcn.h"
#include <windows.h>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cwchar>
#include <exception>
#include <mutex>
#include <string>

namespace {
thread_local std::array<char, 512> error{};
thread_local bool error_pending = false;
std::atomic<HMODULE> backend{nullptr};
std::mutex loader_mutex;
void fail(const char* message, DWORD code) noexcept {
    std::snprintf(error.data(), error.size(), "AndroDos ART palette: %s (Windows error %lu)", message, code);
    error_pending = true;
}
}
extern "C" void* androdos_palette_dlopen(const char* name, int flags) noexcept {
    if (!name || std::strcmp(name, "libartpalette-system.so") != 0 || flags != (RTLD_NOW | RTLD_GLOBAL | RTLD_NODELETE)) {
        fail("unsupported library or flags", ERROR_INVALID_PARAMETER); return nullptr;
    }
    std::lock_guard lock(loader_mutex);
    if (auto* loaded = backend.load()) return loaded;
    // Resolve beside this compiled client, never from CWD, PATH or a user DLL
    // search directory. This is a trusted adjacent Windows component.
    HMODULE owner = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&androdos_palette_dlopen), &owner)) {
        fail("cannot identify client module", GetLastError()); return nullptr;
    }
    std::array<wchar_t, 32768> path{};
    const auto n = GetModuleFileNameW(owner, path.data(), static_cast<DWORD>(path.size()));
    if (n == 0 || n >= path.size()) { fail("invalid client path", GetLastError()); return nullptr; }
    auto* slash = std::wcsrchr(path.data(), L'\\');
    if (!slash || path.size() - static_cast<size_t>(slash - path.data()) < 40) {
        fail("client directory is too long", ERROR_FILENAME_EXCED_RANGE); return nullptr;
    }
    wcscpy_s(slash + 1, path.size() - static_cast<size_t>(slash + 1 - path.data()), L"AndroDos.ArtPalette.System.dll");
    const auto attributes = GetFileAttributesW(path.data());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
        fail("adjacent backend missing or not a regular file", ERROR_FILE_NOT_FOUND); return nullptr;
    }
    auto* loaded = LoadLibraryExW(path.data(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!loaded) { fail("cannot load adjacent backend", GetLastError()); return nullptr; }
    backend.store(loaded);
    // The original client requests NODELETE: retain this reference for the
    // process lifetime. No globally exported host symbol table is introduced.
    return loaded;
}
extern "C" void* androdos_palette_dlsym(void* handle, const char* name) noexcept {
    if (!handle || handle != backend.load() || !name) { fail("invalid backend handle", ERROR_INVALID_HANDLE); return nullptr; }
    const auto address = GetProcAddress(static_cast<HMODULE>(handle), name);
    if (!address) { fail("backend API not implemented", GetLastError()); return nullptr; }
    return reinterpret_cast<void*>(address);
}
extern "C" const char* androdos_palette_dlerror() noexcept {
    if (!error_pending) return nullptr;
    error_pending = false; return error.data();
}
extern "C" __declspec(noreturn) void __android_log_assert(const char*, const char* tag, const char* format, ...) {
    std::fprintf(stderr, "ART palette fatal [%s]: ", tag ? tag : "");
    va_list args; va_start(args, format); std::vfprintf(stderr, format, args); va_end(args);
    std::fputc('\n', stderr); std::fflush(stderr);
    // A deterministic fatal port of Android's log assertion. No success or
    // silent no-backend fallback is allowed by the original client.
    TerminateProcess(GetCurrentProcess(), 86);
    std::terminate();
}
