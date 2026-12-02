#include "palette/palette.h"
#include "dlfcn.h"
#include <windows.h>
#include <array>
#include <atomic>
#include <barrier>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

int main(int argc, char** argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    unsigned checks = 0;
    auto check = [&](bool ok) { if (!ok) throw std::runtime_error("palette Windows check " + std::to_string(checks + 1)); ++checks; };
    try {
        if (argc == 2 && std::string(argv[1]) == "--require-backend") {
            bool enabled = false; PaletteTraceEnabled(&enabled); return 99;
        }
        if (argc == 2 && std::string(argv[1]) == "--hold") {
            std::cout << GetCurrentThreadId() << std::endl; Sleep(30000); return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--reject-foreign") {
            const auto tid = std::stoi(argv[2]); int32_t value = 777;
            check(PaletteSchedGetPriority(tid, &value) == PALETTE_STATUS_CHECK_ERRNO && errno == EACCES && value == 777);
            check(PaletteSchedSetPriority(tid, 1) == PALETTE_STATUS_CHECK_ERRNO && errno == EACCES);
            std::cout << "{\"foreign_thread_rejected\":true}\n"; return 0;
        }
        // Race first use through the unmodified AOSP singleton. Each worker
        // must own its own span stack and actually change its kernel priority.
        std::barrier start(8);
        std::atomic<unsigned> failures{0};
        std::vector<std::thread> workers;
        for (unsigned i = 0; i < 8; ++i) workers.emplace_back([&] {
            start.arrive_and_wait(); bool enabled = false;
            auto accept = [&](bool ok) { if (!ok) ++failures; };
            accept(PaletteTraceEnabled(&enabled) == PALETTE_STATUS_OK && enabled);
            accept(PaletteTraceBegin("worker-span") == PALETTE_STATUS_OK);
            Sleep(1);
            accept(PaletteTraceEnd() == PALETTE_STATUS_OK);
            accept(PaletteTraceEnd() == PALETTE_STATUS_INVALID_ARGUMENT);
            accept(PaletteSchedSetPriority(0, 1) == PALETTE_STATUS_OK);
            accept(GetThreadPriority(GetCurrentThread()) == THREAD_PRIORITY_LOWEST);
        });
        for (auto& worker : workers) worker.join();
        check(failures.load() == 0);
        const auto saved_priority = GetThreadPriority(GetCurrentThread());
        check(saved_priority != THREAD_PRIORITY_ERROR_RETURN);
        struct Restore { int value; ~Restore() { SetThreadPriority(GetCurrentThread(), value); } } restore{saved_priority};
        const int levels[] = {-2, -2, -1, -1, 0, 1, 1, 2, 2, 2};
        const int canonical[] = {1, 1, 3, 3, 5, 6, 6, 8, 8, 8};
        for (int32_t priority = 1; priority <= 10; ++priority) {
            check(PaletteSchedSetPriority(0, priority) == PALETTE_STATUS_OK);
            check(GetThreadPriority(GetCurrentThread()) == levels[priority - 1]);
            int32_t actual = 777;
            check(PaletteSchedGetPriority(0, &actual) == PALETTE_STATUS_OK && actual == canonical[priority - 1]);
        }
        check(PaletteSchedSetPriority(0, 5) == PALETTE_STATUS_OK);
        int32_t value = 777;
        check(PaletteSchedGetPriority(0, nullptr) == PALETTE_STATUS_INVALID_ARGUMENT);
        check(PaletteSchedGetPriority(-1, &value) == PALETTE_STATUS_INVALID_ARGUMENT && value == 777);
        check(PaletteSchedSetPriority(0, 0) == PALETTE_STATUS_INVALID_ARGUMENT);
        check(PaletteSchedSetPriority(0, 11) == PALETTE_STATUS_INVALID_ARGUMENT);
        errno = 0;
        check(PaletteSchedGetPriority(INT_MAX, &value) == PALETTE_STATUS_CHECK_ERRNO && errno == ESRCH && value == 777);
        // Address another live thread in this process, then prove its kernel
        // priority changed, independently of the palette GetPriority result.
        std::promise<DWORD> identity; auto tid = identity.get_future();
        std::promise<void> release; auto released = release.get_future();
        std::thread held([&] { identity.set_value(GetCurrentThreadId()); released.wait(); });
        const auto id = tid.get();
        const bool changed = id <= INT_MAX && PaletteSchedSetPriority(static_cast<int32_t>(id), 1) == PALETTE_STATUS_OK;
        const auto kernel = GetThreadPriority(held.native_handle());
        release.set_value(); held.join();
        check(changed && kernel == THREAD_PRIORITY_LOWEST);
        check(PaletteTraceEnabled(nullptr) == PALETTE_STATUS_INVALID_ARGUMENT);
        check(PaletteTraceEnd() == PALETTE_STATUS_INVALID_ARGUMENT);
        check(PaletteTraceBegin(nullptr) == PALETTE_STATUS_INVALID_ARGUMENT);
        check(PaletteTraceBegin("") == PALETTE_STATUS_INVALID_ARGUMENT);
        std::string long_name(4097, 'x');
        check(PaletteTraceBegin(long_name.c_str()) == PALETTE_STATUS_INVALID_ARGUMENT);
        long_name.resize(4096);
        check(PaletteTraceBegin(long_name.c_str()) == PALETTE_STATUS_OK);
        Sleep(1); check(PaletteTraceEnd() == PALETTE_STATUS_OK);
        for (unsigned i = 0; i < 64; ++i) check(PaletteTraceBegin("nested") == PALETTE_STATUS_OK);
        check(PaletteTraceBegin("overflow") == PALETTE_STATUS_INVALID_ARGUMENT);
        for (unsigned i = 0; i < 64; ++i) check(PaletteTraceEnd() == PALETTE_STATUS_OK);
        bool unsupported = true; int fd = 777; char debug[8] = "intact";
        check(PaletteShouldReportJniInvocations(&unsupported) == PALETTE_STATUS_NOT_SUPPORTED && unsupported);
        check(PaletteAshmemCreateRegion("probe", 4096, &fd) == PALETTE_STATUS_NOT_SUPPORTED && fd == 777);
        check(PaletteDebugStoreGetString(debug, sizeof(debug)) == PALETTE_STATUS_NOT_SUPPORTED && std::string(debug) == "intact");
        const auto flags = RTLD_NOW | RTLD_GLOBAL | RTLD_NODELETE;
        check(dlopen("kernel32.dll", flags) == nullptr && dlerror() != nullptr && dlerror() == nullptr);
        check(dlopen("../libartpalette-system.so", flags) == nullptr);
        check(dlopen("libartpalette-system.so", 0) == nullptr);
        auto* handle = dlopen("libartpalette-system.so", flags); check(handle != nullptr);
        check(dlsym(reinterpret_cast<void*>(1), "PaletteTraceEnd") == nullptr);
        auto* raw = dlsym(handle, "AndroDosPaletteSnapshot"); check(raw != nullptr);
        using Snapshot = void (*)(uint64_t*);
        const auto snapshot = reinterpret_cast<Snapshot>(raw);
        std::array<uint64_t, 6> stats{}; snapshot(stats.data());
        check(stats[0] == 73 && stats[1] == 73 && stats[2] == 0 && stats[3] == 14 && stats[4] > 0 && stats[5] > 0);
        std::cout << "{\"passed\":true,\"original_aosp_palette_client\":true,\"windows_kernel_priority_verified\":true,"
            "\"worker_threads\":8,\"timed_spans\":73,\"unsupported_preserved\":true,\"checks\":" << checks
            << ",\"java_executed\":false,\"art_vm_created\":false,\"appcontainer_verified\":false}\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << " errno=" << errno << "\n"; return 1; }
}
