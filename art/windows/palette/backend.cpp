// AndroDos Windows implementation of five real ART palette services.
// Other methods are absent, preserving the original client's NOT_SUPPORTED.
#include "palette/palette.h"
#include <windows.h>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstring>

namespace {
thread_local std::array<uint64_t, 64> starts{};
thread_local size_t depth = 0;
std::atomic<uint64_t> begins{0}, ends{0}, elapsed{0}, errors{0}, names{0};
bool now(uint64_t& value) noexcept {
    LARGE_INTEGER ticks{}, frequency{};
    if (!QueryPerformanceCounter(&ticks) || !QueryPerformanceFrequency(&frequency) || ticks.QuadPart < 0 || frequency.QuadPart <= 0) {
        errno = EIO; return false;
    }
    const auto t = static_cast<uint64_t>(ticks.QuadPart), f = static_cast<uint64_t>(frequency.QuadPart);
    if (t / f > UINT64_MAX / 1000000000 || f > UINT64_MAX / 1000000000) { errno = EOVERFLOW; return false; }
    value = (t / f) * 1000000000 + ((t % f) * 1000000000) / f;
    return true;
}
palette_status_t os_error(DWORD code) noexcept {
    errno = code == ERROR_ACCESS_DENIED ? EACCES :
        code == ERROR_INVALID_PARAMETER || code == ERROR_INVALID_HANDLE ? ESRCH : EIO;
    return PALETTE_STATUS_CHECK_ERRNO;
}
struct Thread {
    HANDLE handle = nullptr;
    bool owned = false;
    ~Thread() { if (owned && handle) CloseHandle(handle); }
    palette_status_t open(int32_t tid, bool writing) noexcept {
        if (tid == 0) { handle = GetCurrentThread(); return PALETTE_STATUS_OK; }
        handle = OpenThread(THREAD_QUERY_LIMITED_INFORMATION | (writing ? THREAD_SET_INFORMATION : 0), FALSE, static_cast<DWORD>(tid));
        if (!handle) return os_error(GetLastError());
        owned = true;
        const auto owner = GetProcessIdOfThread(handle);
        if (owner == 0) return os_error(GetLastError());
        if (owner != GetCurrentProcessId()) return os_error(ERROR_ACCESS_DENIED);
        return PALETTE_STATUS_OK;
    }
};
// Five non-realtime Windows levels are an explicit coarse Java priority policy.
constexpr std::array<int, 10> priorities{-2, -2, -1, -1, 0, 1, 1, 2, 2, 2};
}
extern "C" palette_status_t PaletteSchedSetPriority(int32_t tid, int32_t priority) {
    if (tid < 0 || priority < 1 || priority > 10) return PALETTE_STATUS_INVALID_ARGUMENT;
    Thread thread;
    const auto opened = thread.open(tid, true); if (opened != PALETTE_STATUS_OK) return opened;
    if (!SetThreadPriority(thread.handle, priorities[static_cast<size_t>(priority - 1)])) return os_error(GetLastError());
    return PALETTE_STATUS_OK;
}
extern "C" palette_status_t PaletteSchedGetPriority(int32_t tid, int32_t* priority) {
    if (tid < 0 || !priority) return PALETTE_STATUS_INVALID_ARGUMENT;
    Thread thread;
    const auto opened = thread.open(tid, false); if (opened != PALETTE_STATUS_OK) return opened;
    const auto actual = GetThreadPriority(thread.handle);
    if (actual == THREAD_PRIORITY_ERROR_RETURN) return os_error(GetLastError());
    *priority = actual <= -2 ? 1 : actual == -1 ? 3 : actual == 0 ? 5 : actual == 1 ? 6 : 8;
    return PALETTE_STATUS_OK;
}
extern "C" palette_status_t PaletteTraceEnabled(bool* enabled) {
    if (!enabled) { ++errors; return PALETTE_STATUS_INVALID_ARGUMENT; }
    *enabled = true; return PALETTE_STATUS_OK;
}
extern "C" palette_status_t PaletteTraceBegin(const char* name) {
    if (!name || depth == starts.size()) { ++errors; return PALETTE_STATUS_INVALID_ARGUMENT; }
    const auto length = strnlen(name, 4097);
    if (length == 0 || length > 4096) { ++errors; return PALETTE_STATUS_INVALID_ARGUMENT; }
    uint64_t start = 0;
    if (!now(start)) return PALETTE_STATUS_CHECK_ERRNO;
    starts[depth++] = start; names += length; ++begins;
    return PALETTE_STATUS_OK;
}
extern "C" palette_status_t PaletteTraceEnd() {
    if (depth == 0) { ++errors; return PALETTE_STATUS_INVALID_ARGUMENT; }
    uint64_t stop = 0;
    if (!now(stop)) return PALETTE_STATUS_CHECK_ERRNO;
    const auto start = starts[--depth];
    if (stop < start) { errno = EIO; return PALETTE_STATUS_CHECK_ERRNO; }
    elapsed += stop - start; ++ends; return PALETTE_STATUS_OK;
}
extern "C" void AndroDosPaletteSnapshot(uint64_t values[6]) {
    values[0] = begins.load(); values[1] = ends.load(); values[2] = depth;
    values[3] = errors.load(); values[4] = elapsed.load(); values[5] = names.load();
}
