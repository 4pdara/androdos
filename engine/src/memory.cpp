#include "memory.hpp"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <stdexcept>

namespace androdos {
namespace {
bool pages(uint64_t address, uint64_t bytes) { return bytes != 0 && (address & 4095) == 0 && (bytes & 4095) == 0; }
int64_t permission(uint64_t flags) {
    if ((flags & (ADR_WRITE | ADR_EXEC)) == (ADR_WRITE | ADR_EXEC)) return ADR_EACCES;
    if (flags != 0 && flags != ADR_READ && flags != (ADR_READ | ADR_WRITE) && flags != (ADR_READ | ADR_EXEC)) return ADR_EINVAL;
    return 0;
}
DWORD native_protection(uint64_t flags) {
    return flags == 0 ? PAGE_NOACCESS : (flags & ADR_EXEC) ? PAGE_EXECUTE_READ :
        (flags & ADR_WRITE) ? PAGE_READWRITE : PAGE_READONLY;
}
}
MemoryArena::MemoryArena() {
    SYSTEM_INFO info{}; GetSystemInfo(&info);
    if (info.dwPageSize != 4096) throw std::runtime_error("Resource ABI requires 4096-byte pages");
}
MemoryArena::~MemoryArena() { close(); }
std::map<uint64_t, MemoryArena::Region>::iterator MemoryArena::find(uint64_t address, uint64_t bytes) {
    auto next = regions_.upper_bound(address);
    if (next == regions_.begin()) return regions_.end();
    --next;
    const auto offset = address - next->first;
    if (offset >= next->second.bytes || bytes > next->second.bytes - offset) return regions_.end();
    return next;
}
int64_t MemoryArena::map(uint64_t bytes, uint64_t flags) {
    return allocate(bytes, flags, false);
}
int64_t MemoryArena::map_low4g(uint64_t bytes, uint64_t flags) {
    return allocate(bytes, flags, true);
}
int64_t MemoryArena::allocate(uint64_t bytes, uint64_t flags, bool low4g) {
    if (!pages(0, bytes) || bytes > 4 * 1024 * 1024) return ADR_EINVAL;
    const auto error = permission(flags); if (error) return error;
    std::lock_guard lock(mutex_);
    if (regions_.size() >= 16 || bytes > 16 * 1024 * 1024 - stats_.live_bytes) return ADR_ENOMEM;
    Region region{bytes, std::vector<uint8_t>(static_cast<size_t>(bytes / 4096), static_cast<uint8_t>(flags)), 0};
    void* address = nullptr;
    if (low4g) {
        // Query candidates, then reserve an exact free address atomically.
        // Bound retries under concurrent allocation; never replace a mapping
        // and never retry above the low-address limit.
        constexpr uint64_t ceiling = UINT64_C(0xffff0000);
        SYSTEM_INFO system{}; GetSystemInfo(&system);
        const uint64_t granularity = system.dwAllocationGranularity;
        uint64_t cursor = granularity;
        for (unsigned attempt = 0; attempt < 65536 && cursor < ceiling; ++attempt) {
            MEMORY_BASIC_INFORMATION candidate{};
            if (VirtualQuery(reinterpret_cast<void*>(cursor), &candidate, sizeof(candidate)) != sizeof(candidate)) break;
            const auto candidate_base = reinterpret_cast<uint64_t>(candidate.BaseAddress);
            if (candidate.RegionSize > UINT64_MAX - candidate_base) break;
            const auto next = candidate_base + candidate.RegionSize;
            if (next <= cursor) break;
            const auto end = std::min(next, ceiling);
            const auto start = (cursor + granularity - 1) & ~(granularity - 1);
            if (candidate.State == MEM_FREE && start < end && bytes <= end - start) {
                address = VirtualAlloc(reinterpret_cast<void*>(start), static_cast<SIZE_T>(bytes),
                    MEM_RESERVE | MEM_COMMIT, native_protection(flags));
                if (address) break;
                // A racing reservation can occupy the selected base. Other
                // failures (e.g. commit exhaustion) do not justify rescanning.
                if (GetLastError() != ERROR_INVALID_ADDRESS) break;
                cursor = start + granularity;
            } else cursor = next;
        }
    } else {
        address = VirtualAlloc(nullptr, static_cast<SIZE_T>(bytes), MEM_RESERVE | MEM_COMMIT, native_protection(flags));
    }
    if (!address) return ADR_ENOMEM;
    const auto base = reinterpret_cast<uint64_t>(address);
    if (low4g && (base < 0x10000 || base >= UINT64_C(0x100000000) || bytes >= UINT64_C(0x100000000) - base)) {
        if (!VirtualFree(address, 0, MEM_RELEASE)) std::terminate();
        return ADR_EIO;
    }
    try { regions_.emplace(reinterpret_cast<uint64_t>(address), std::move(region)); }
    catch (...) { VirtualFree(address, 0, MEM_RELEASE); throw; }
    ++stats_.maps_created; ++stats_.live_maps; stats_.live_bytes += bytes;
    if (low4g) {
        ++stats_.low4g_maps_created;
        stats_.low4g_highest_end = std::max(stats_.low4g_highest_end, base + bytes);
    }
    stats_.peak_bytes = std::max(stats_.peak_bytes, stats_.live_bytes);
    return static_cast<int64_t>(reinterpret_cast<uint64_t>(address));
}
int64_t MemoryArena::protect(uint64_t address, uint64_t bytes, uint64_t flags) {
    if (!pages(address, bytes)) return ADR_EINVAL;
    const auto error = permission(flags); if (error) return error;
    std::lock_guard lock(mutex_);
    auto region = find(address, bytes); if (region == regions_.end()) return ADR_ENOENT;
    if (region->second.pins != 0) return ADR_EBUSY;
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(address), static_cast<SIZE_T>(bytes), native_protection(flags), &old)) return ADR_EACCES;
    bool cache_failed = false;
    if ((flags & ADR_EXEC) && !FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(address), static_cast<SIZE_T>(bytes))) {
        // Do not expose code whose instruction-cache synchronization failed.
        if (!VirtualProtect(reinterpret_cast<void*>(address), static_cast<SIZE_T>(bytes), PAGE_NOACCESS, &old)) std::terminate();
        flags = 0; cache_failed = true;
    }
    const auto first = static_cast<size_t>((address - region->first) / 4096);
    std::fill_n(region->second.pages.begin() + static_cast<ptrdiff_t>(first), static_cast<size_t>(bytes / 4096), static_cast<uint8_t>(flags));
    ++stats_.protect_calls;
    return cache_failed ? ADR_EIO : 0;
}
int64_t MemoryArena::unmap(uint64_t address, uint64_t bytes) {
    if (!pages(address, bytes)) return ADR_EINVAL;
    std::lock_guard lock(mutex_);
    auto region = regions_.find(address); if (region == regions_.end()) return ADR_ENOENT;
    if (bytes != region->second.bytes) return ADR_EINVAL;
    if (region->second.pins != 0) return ADR_EBUSY;
    if (!VirtualFree(reinterpret_cast<void*>(address), 0, MEM_RELEASE)) return ADR_EIO;
    stats_.live_bytes -= bytes; --stats_.live_maps; ++stats_.explicit_unmaps;
    regions_.erase(region); return 0;
}
int64_t MemoryArena::pin(uint64_t address, uint8_t required) {
    if ((address & ((required & ADR_EXEC) ? 0u : 3u)) != 0) return ADR_EINVAL;
    std::lock_guard lock(mutex_);
    auto region = find(address, (required & ADR_EXEC) ? 1u : 4u);
    if (region == regions_.end()) return ADR_ENOENT;
    const auto page = static_cast<size_t>((address - region->first) / 4096);
    if ((region->second.pages[page] & required) != required) return ADR_EACCES;
    ++region->second.pins; return 0;
}
void MemoryArena::unpin(uint64_t address) noexcept {
    std::lock_guard lock(mutex_);
    auto region = find(address, 1);
    if (region == regions_.end() || region->second.pins == 0) std::terminate();
    --region->second.pins;
}
int64_t MemoryArena::wait(uint64_t address, uint64_t expected, uint64_t timeout_ms) {
    if (expected > UINT32_MAX || timeout_ms > 5000) return ADR_EINVAL;
    const auto error = pin(address, ADR_READ | ADR_WRITE); if (error) return error;
    struct Lease { MemoryArena& memory; uint64_t address; ~Lease() { memory.unpin(address); } } lease{*this, address};
    auto* word = reinterpret_cast<uint32_t*>(address);
    const auto wanted = static_cast<uint32_t>(expected);
    if (std::atomic_ref<uint32_t>(*word).load(std::memory_order_acquire) != wanted) return ADR_EAGAIN;
    { std::lock_guard lock(mutex_); ++stats_.waits; }
    uint32_t compare = wanted;
    if (WaitOnAddress(word, &compare, sizeof(compare), static_cast<DWORD>(timeout_ms))) return 0;
    return GetLastError() == ERROR_TIMEOUT ? ADR_ETIMEDOUT : ADR_EIO;
}
int64_t MemoryArena::wake(uint64_t address, uint64_t all) {
    if (all > 1 || (address & 3) != 0) return ADR_EINVAL;
    std::lock_guard lock(mutex_);
    auto region = find(address, 4); if (region == regions_.end()) return ADR_ENOENT;
    const auto page = static_cast<size_t>((address - region->first) / 4096);
    if ((region->second.pages[page] & (ADR_READ | ADR_WRITE)) != (ADR_READ | ADR_WRITE)) return ADR_EACCES;
    if (all) WakeByAddressAll(reinterpret_cast<void*>(address)); else WakeByAddressSingle(reinterpret_cast<void*>(address));
    ++stats_.wakes; return 0; // Windows does not return a count of awakened waiters.
}
bool MemoryArena::writable(uint64_t address, uint64_t size) {
    if (size == 0) return false;
    std::lock_guard lock(mutex_);
    auto region = find(address, size); if (region == regions_.end()) return false;
    const auto first = static_cast<size_t>((address - region->first) / 4096);
    const auto last = static_cast<size_t>((address - region->first + size - 1) / 4096);
    for (auto page = first; page <= last; ++page)
        if ((region->second.pages[page] & (ADR_READ | ADR_WRITE)) != (ADR_READ | ADR_WRITE)) return false;
    return true;
}
uint64_t MemoryArena::pinned_regions() const {
    std::lock_guard lock(mutex_); uint64_t count = 0;
    for (const auto& [address, region] : regions_) { (void)address; if (region.pins != 0) ++count; }
    return count;
}
void MemoryArena::close() noexcept {
    std::lock_guard lock(mutex_);
    for (auto it = regions_.begin(); it != regions_.end();) {
        if (it->second.pins == 0 && VirtualFree(reinterpret_cast<void*>(it->first), 0, MEM_RELEASE)) {
            stats_.live_bytes -= it->second.bytes; --stats_.live_maps; ++stats_.automatic_unmaps;
            it = regions_.erase(it);
        } else ++it;
    }
}
GuestResourceStats MemoryArena::stats() const { std::lock_guard lock(mutex_); return stats_; }
}
