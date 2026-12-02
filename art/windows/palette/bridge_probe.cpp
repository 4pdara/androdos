#include "palette_abi.h"
#include "resource.h"
#include <windows.h>
#include <iostream>
#include <stdexcept>
#include <string>
extern "C" int64_t AndroDosPaletteCall(uint64_t, uint64_t) noexcept;
extern "C" int64_t AndroDosPaletteThreadExit() noexcept;
extern "C" int64_t AndroDosPaletteReadStats(AdrPaletteStats*) noexcept;
int main() {
    unsigned checks = 0;
    auto check = [&](bool ok) { if (!ok) throw std::runtime_error("Palette bridge check " + std::to_string(checks + 1)); ++checks; };
    const auto before = GetThreadPriority(GetCurrentThread());
    try {
        check(before != THREAD_PRIORITY_ERROR_RETURN);
        check(AndroDosPaletteCall(UINT64_MAX, 0) == ADR_EINVAL);
        check(AndroDosPaletteCall(ADR_PALETTE_GET_PRIORITY, UINT64_MAX) == ADR_EINVAL);
        check(AndroDosPaletteCall(ADR_PALETTE_SET_PRIORITY, 11) == ADR_EINVAL);
        check(AndroDosPaletteCall(ADR_PALETTE_SET_PRIORITY, 1) == 0);
        check(GetThreadPriority(GetCurrentThread()) == THREAD_PRIORITY_LOWEST);
        check(AndroDosPaletteCall(ADR_PALETTE_GET_PRIORITY, 0) == 1);
        check(AndroDosPaletteCall(ADR_PALETTE_TRACE_BEGIN, 1) == 0);
        check(AndroDosPaletteCall(ADR_PALETTE_TRACE_BEGIN, 64) == 0);
        check(AndroDosPaletteCall(ADR_PALETTE_TRACE_DEPTH, 0) == 2);
        Sleep(1);
        check(AndroDosPaletteCall(ADR_PALETTE_UNSUPPORTED, 0) == ADR_ENOSYS);
        check(AndroDosPaletteThreadExit() == 0);
        check(GetThreadPriority(GetCurrentThread()) == before);
        check(AndroDosPaletteThreadExit() == 0);
        AdrPaletteStats stats{};
        check(sizeof(stats) == 80 && AndroDosPaletteReadStats(&stats) == 0);
        check(stats.version == ADR_PALETTE_VERSION && stats.priority_verified == 1);
        check(stats.thread_cleanups == 1 && stats.automatic_ends == 2);
        check(stats.begins == 2 && stats.ends == 2 && stats.nanos > 0);
        check(stats.cleanup_errors == 0 && stats.errors == 0);
        check(AndroDosPaletteReadStats(nullptr) == ADR_EINVAL);
        std::cout << "{\"passed\":true,\"checks\":" << checks << ",\"real_priority_restored\":true,\"open_spans_unwound\":2}\n";
        return 0;
    } catch (const std::exception& error) { SetThreadPriority(GetCurrentThread(), before); std::cerr << error.what() << "\n"; return 1; }
}
