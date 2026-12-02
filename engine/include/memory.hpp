#pragma once
#include "resource.h"
#include <map>
#include <mutex>
#include <vector>

namespace androdos {
class MemoryArena {
    struct Region { uint64_t bytes; std::vector<uint8_t> pages; uint64_t pins = 0; };
    mutable std::mutex mutex_;
    std::map<uint64_t, Region> regions_;
    GuestResourceStats stats_{};
    std::map<uint64_t, Region>::iterator find(uint64_t address, uint64_t size);
    int64_t pin(uint64_t address, uint8_t required);
    void unpin(uint64_t address) noexcept;
    int64_t allocate(uint64_t bytes, uint64_t protection, bool low4g);
public:
    MemoryArena();
    ~MemoryArena();
    MemoryArena(const MemoryArena&) = delete;
    int64_t map(uint64_t bytes, uint64_t protection);
    int64_t map_low4g(uint64_t bytes, uint64_t protection);
    int64_t protect(uint64_t address, uint64_t bytes, uint64_t protection);
    int64_t unmap(uint64_t address, uint64_t bytes);
    int64_t wait(uint64_t address, uint64_t expected, uint64_t timeout_ms);
    int64_t wake(uint64_t address, uint64_t all);
    int64_t pin_executable(uint64_t address) { return pin(address, ADR_READ | ADR_EXEC); }
    void unpin_executable(uint64_t address) noexcept { unpin(address); }
    bool writable(uint64_t address, uint64_t size);
    uint64_t pinned_regions() const;
    void close() noexcept;
    GuestResourceStats stats() const;
};
}
