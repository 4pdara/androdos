#include "memory.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <iostream>
#include <thread>
#include <windows.h>

using namespace androdos;
int main() {
    unsigned checks = 0;
    auto require = [&](bool ok) { if (!ok) throw std::runtime_error("Memory check failed: " + std::to_string(checks + 1)); ++checks; };
    try {
        MemoryArena arena;
        require(arena.map(0, 3) == ADR_EINVAL && arena.map(1, 3) == ADR_EINVAL);
        require(arena.map(4096, 7) == ADR_EACCES && arena.map(4096, 4) == ADR_EINVAL);
        const auto allocated = arena.map(8192, 3); require(allocated > 0);
        const auto address = static_cast<uint64_t>(allocated);
        auto* word = reinterpret_cast<uint32_t*>(address);
        require(word[0] == 0 && word[2047] == 0);
        require(arena.protect(address + 4096, 4096, ADR_READ) == 0);
        require(arena.protect(address, 12288, ADR_READ) == ADR_ENOENT);
        require(arena.protect(address + 1, 4096, ADR_READ) == ADR_EINVAL);
        require(arena.unmap(address + 4096, 4096) == ADR_ENOENT);
        require(arena.unmap(address, 4096) == ADR_EINVAL);
        require(arena.wait(address, 1, 0) == ADR_EAGAIN);
        require(arena.wait(address, 0, 0) == ADR_ETIMEDOUT);
        require(arena.wait(address + 4096, 0, 0) == ADR_EACCES);
        auto waiting = std::async(std::launch::async, [&]() -> int64_t {
            while (std::atomic_ref<uint32_t>(*word).load(std::memory_order_acquire) == 0) {
                const auto status = arena.wait(address, 0, 2000);
                if (status != 0 && status != ADR_EAGAIN) return status;
            }
            return 0;
        });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while (arena.pinned_regions() == 0 && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
        require(arena.pinned_regions() == 1);
        std::atomic_ref<uint32_t>(*word).store(1, std::memory_order_release);
        require(arena.wake(address, 1) == 0 && waiting.get() == 0);
        require(arena.pinned_regions() == 0);
        require(arena.protect(address, 4096, ADR_READ | ADR_EXEC) == 0);
        require(arena.pin_executable(address) == 0);
        require(arena.protect(address, 4096, 3) == ADR_EBUSY && arena.unmap(address, 8192) == ADR_EBUSY);
        arena.close(); require(arena.stats().live_maps == 1); // An execution lease retains its allocation.
        arena.unpin_executable(address);
        require(arena.protect(address, 4096, 0) == 0);
        require(arena.protect(address, 4096, 3) == 0);
        require(arena.unmap(address, 8192) == 0 && arena.unmap(address, 8192) == ADR_ENOENT);
        for (unsigned round = 0; round < 1000; ++round) {
            const auto page = arena.map(4096, 3); require(page > 0);
            require(*reinterpret_cast<uint64_t*>(page) == 0);
            *reinterpret_cast<uint64_t*>(page) = 19;
            require(arena.unmap(static_cast<uint64_t>(page), 4096) == 0);
        }
        uint64_t blocks[4]{};
        for (auto& block : blocks) { const auto value = arena.map(4 * 1024 * 1024, 3); require(value > 0); block = static_cast<uint64_t>(value); }
        require(arena.map(4096, 3) == ADR_ENOMEM);
        arena.close(); require(arena.stats().live_maps == 0 && arena.stats().live_bytes == 0);
        uint64_t slots[16]{};
        for (auto& slot : slots) { const auto value = arena.map(4096, 3); require(value > 0); slot = static_cast<uint64_t>(value); }
        require(arena.map(4096, 3) == ADR_ENOMEM);
        arena.close();
        require(arena.stats().live_maps == 0 && arena.stats().automatic_unmaps == 20);
        std::cout << "Existing memory checks passed; starting low-address tests" << std::endl;
        MemoryArena low;
        require(low.map_low4g(0, 3) == ADR_EINVAL && low.map_low4g(4097, 3) == ADR_EINVAL);
        require(low.map_low4g(UINT64_MAX, 3) == ADR_EINVAL && low.map_low4g(4096, 8) == ADR_EINVAL);
        require(low.map_low4g(4096, 7) == ADR_EACCES && low.stats().maps_created == 0);
        const auto low_page = low.map_low4g(8192, ADR_READ | ADR_WRITE);
        require(low_page >= 0x10000 && static_cast<uint64_t>(low_page) + 8192 < UINT64_C(0x100000000));
        auto* low_words = reinterpret_cast<uint64_t*>(low_page);
        require(low_words[0] == 0 && low_words[1023] == 0);
        low_words[0] = 912; low_words[1023] = 913;
        require(low.protect(static_cast<uint64_t>(low_page) + 4096, 4096, ADR_READ) == 0);
        MEMORY_BASIC_INFORMATION actual{};
        require(VirtualQuery(low_words + 512, &actual, sizeof(actual)) == sizeof(actual) && actual.Protect == PAGE_READONLY);
        require(low_words[0] == 912 && low_words[1023] == 913);
        require(low.protect(static_cast<uint64_t>(low_page), 4096, ADR_READ | ADR_EXEC) == 0);
        require(low.pin_executable(static_cast<uint64_t>(low_page)) == 0);
        require(low.unmap(static_cast<uint64_t>(low_page), 8192) == ADR_EBUSY);
        low.unpin_executable(static_cast<uint64_t>(low_page));
        require(low.unmap(static_cast<uint64_t>(low_page), 8192) == 0);
        std::cout << "Low-address permissions and leases passed; testing exhaustion" << std::endl;
        // Independent OS reservations occupy every available low-address hole.
        // Exhausting low addresses must not silently return a high allocation.
        {
            struct Reservations {
                std::vector<void*> values;
                ~Reservations() { for (auto* value : values) if (!VirtualFree(value, 0, MEM_RELEASE)) std::terminate(); }
            } reservations;
            SYSTEM_INFO system{}; GetSystemInfo(&system);
            const uint64_t granularity = system.dwAllocationGranularity;
            for (uint64_t cursor = 0x10000; cursor < UINT64_C(0xffff0000);) {
                MEMORY_BASIC_INFORMATION region{};
                require(VirtualQuery(reinterpret_cast<void*>(cursor), &region, sizeof(region)) == sizeof(region));
                const auto next = reinterpret_cast<uint64_t>(region.BaseAddress) + region.RegionSize;
                require(next > cursor);
                if (region.State == MEM_FREE) {
                    const auto first = (cursor + granularity - 1) & ~(granularity - 1);
                    const auto end = std::min(next, UINT64_C(0xffff0000));
                    if (first < end) {
                        void* reservation = VirtualAlloc(reinterpret_cast<void*>(first), static_cast<SIZE_T>(end - first), MEM_RESERVE, PAGE_NOACCESS);
                        require(reservation == reinterpret_cast<void*>(first));
                        try { reservations.values.push_back(reservation); }
                        catch (...) { VirtualFree(reservation, 0, MEM_RELEASE); throw; }
                    }
                }
                cursor = next;
            }
            const auto before = low.stats().maps_created;
            require(low.map_low4g(4096, 3) == ADR_ENOMEM && low.stats().maps_created == before);
            const auto unrestricted = low.map(4096, 3);
            require(unrestricted > 0 && low.unmap(static_cast<uint64_t>(unrestricted), 4096) == 0);
        }
        std::cout << "Low-address exhaustion rejected without fallback; starting concurrent cycles" << std::endl;
        std::future<bool> workers[4];
        for (auto& worker : workers) worker = std::async(std::launch::async, [&] {
            for (unsigned i = 0; i < 250; ++i) {
                const auto page = low.map_low4g(8192, 3);
                if (page < 0x10000 || static_cast<uint64_t>(page) + 8192 >= UINT64_C(0x100000000)) return false;
                auto* data = reinterpret_cast<uint64_t*>(page);
                if (data[0] != 0 || data[1023] != 0) return false;
                data[0] = 42; data[1023] = 43;
                if (low.unmap(static_cast<uint64_t>(page), 8192) != 0) return false;
            }
            return true;
        });
        for (auto& worker : workers) require(worker.get());
        require(low.stats().low4g_maps_created == 1001 && low.stats().low4g_highest_end < UINT64_C(0x100000000));
        for (unsigned i = 0; i < 16; ++i) require((i & 1 ? low.map(4096, 3) : low.map_low4g(4096, 3)) > 0);
        require(low.map_low4g(4096, 3) == ADR_ENOMEM && low.map(4096, 3) == ADR_ENOMEM);
        low.close(); require(low.stats().live_maps == 0 && low.stats().live_bytes == 0 && low.stats().automatic_unmaps == 16);
        std::cout << "Windows memory lifecycle checks passed: " << checks << "\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << "\n"; return 1; }
}
