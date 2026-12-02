// A pointer-free C boundary keeps the engine's static CRT separate from the
// original palette client's shared CRT. errno is translated inside this DLL.
#include "palette/palette.h"
#include "palette_abi.h"
#include "resource.h"
#include "dlfcn.h"
#include <windows.h>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdio>

namespace {
struct Context { bool attached = false; int priority = 0; unsigned depth = 0; };
thread_local Context context;
std::atomic<uint64_t> calls{0}, verified{0}, cleanups{0}, unwinds{0}, cleanup_errors{0};
int64_t status(palette_status_t value) noexcept {
    if (value == PALETTE_STATUS_OK) return 0;
    if (value == PALETTE_STATUS_INVALID_ARGUMENT) return ADR_EINVAL;
    if (value == PALETTE_STATUS_NOT_SUPPORTED) return ADR_ENOSYS;
    if (value == PALETTE_STATUS_CHECK_ERRNO) {
        if (errno == EACCES || errno == EPERM) return ADR_EACCES;
        if (errno == EINVAL) return ADR_EINVAL;
        if (errno == ESRCH) return ADR_ESRCH;
        if (errno == ENOMEM) return ADR_ENOMEM;
    }
    return ADR_EIO;
}
bool attach() noexcept {
    if (context.attached) return true;
    const auto priority = GetThreadPriority(GetCurrentThread());
    if (priority == THREAD_PRIORITY_ERROR_RETURN) return false;
    context.priority = priority; context.depth = 0; context.attached = true; return true;
}
}
extern "C" int64_t AndroDosPaletteCall(uint64_t operation, uint64_t argument) noexcept {
    ++calls;
    if (operation < ADR_PALETTE_GET_PRIORITY || operation > ADR_PALETTE_UNSUPPORTED ||
        (operation == ADR_PALETTE_SET_PRIORITY && (argument < 1 || argument > 10)) ||
        (operation == ADR_PALETTE_TRACE_BEGIN && (argument < 1 || argument > 64)) ||
        (operation != ADR_PALETTE_SET_PRIORITY && operation != ADR_PALETTE_TRACE_BEGIN && argument != 0)) return ADR_EINVAL;
    try {
        if (!attach()) return ADR_EIO;
        switch (operation) {
        case ADR_PALETTE_GET_PRIORITY: {
            int32_t priority = 0; const auto result = status(PaletteSchedGetPriority(0, &priority));
            return result == 0 ? priority : result;
        }
        case ADR_PALETTE_SET_PRIORITY: {
            const auto result = status(PaletteSchedSetPriority(0, static_cast<int32_t>(argument)));
            if (result != 0) return result;
            // Independently observe the actual kernel setting after the call
            // through the original AOSP client and Windows service provider.
            constexpr int expected[] = {-2, -2, -1, -1, 0, 1, 1, 2, 2, 2};
            if (GetThreadPriority(GetCurrentThread()) != expected[argument - 1]) return ADR_EIO;
            ++verified; return 0;
        }
        case ADR_PALETTE_TRACE_BEGIN: {
            std::array<char, 64> label{};
            std::snprintf(label.data(), label.size(), "androdos-engine-guest-span-%llu", static_cast<unsigned long long>(argument));
            const auto result = status(PaletteTraceBegin(label.data()));
            if (result == 0) ++context.depth;
            return result;
        }
        case ADR_PALETTE_TRACE_END: {
            const auto result = status(PaletteTraceEnd());
            if (result == 0) { if (context.depth == 0) return ADR_EIO; --context.depth; }
            return result;
        }
        case ADR_PALETTE_TRACE_DEPTH: return context.depth;
        case ADR_PALETTE_UNSUPPORTED: {
            bool unchanged = true;
            const auto value = PaletteShouldReportJniInvocations(&unchanged);
            return value == PALETTE_STATUS_NOT_SUPPORTED && unchanged ? ADR_ENOSYS : ADR_EIO;
        }
        default: return ADR_EINVAL;
        }
    } catch (...) { return ADR_EIO; }
}
extern "C" int64_t AndroDosPaletteThreadExit() noexcept {
    if (!context.attached) return 0;
    try {
        while (context.depth != 0) {
            if (PaletteTraceEnd() != PALETTE_STATUS_OK) { ++cleanup_errors; return ADR_EIO; }
            --context.depth; ++unwinds;
        }
        if (!SetThreadPriority(GetCurrentThread(), context.priority) ||
            GetThreadPriority(GetCurrentThread()) != context.priority) { ++cleanup_errors; return ADR_EIO; }
        context.attached = false; ++cleanups; return 0;
    } catch (...) { ++cleanup_errors; return ADR_EIO; }
}
extern "C" int64_t AndroDosPaletteReadStats(AdrPaletteStats* result) noexcept {
    if (!result) return ADR_EINVAL;
    try {
        auto* handle = dlopen("libartpalette-system.so", RTLD_NOW | RTLD_GLOBAL | RTLD_NODELETE);
        auto* address = handle ? dlsym(handle, "AndroDosPaletteSnapshot") : nullptr;
        if (!address) return ADR_EIO;
        using Snapshot = void (*)(uint64_t*);
        std::array<uint64_t, 6> actual{}; reinterpret_cast<Snapshot>(address)(actual.data());
        *result = {ADR_PALETTE_VERSION, calls.load(), verified.load(), cleanups.load(), unwinds.load(),
            actual[0], actual[1], actual[4], actual[3], cleanup_errors.load()};
        return 0;
    } catch (...) { return ADR_EIO; }
}
