#include "memory.hpp"
#include <atomic>
#include <chrono>
#include <future>
#include <iostream>
#include <thread>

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
        std::cout << "Windows memory lifecycle checks passed: " << checks << "\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << "\n"; return 1; }
}
