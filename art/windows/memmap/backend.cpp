// Windows storage for the original ART MemMap class. No upstream Windows no-op backend.
#include "base/mem_map.h"
#include "base/mman.h"
#include "port.h"
#include "memmap_abi.h"
#include <windows.h>
#ifdef ERROR
#undef ERROR
#endif
#ifdef ZeroMemory
#undef ZeroMemory
#endif
#include <io.h>
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <map>
#include <mutex>
#include <new>
#include <utility>
#include <vector>

namespace {
constexpr size_t page_size = 4096;
constexpr size_t budget = ANDRODOS_MEMMAP_BUDGET_BYTES;
constexpr uint8_t unmapped = 255;
struct Region {
    void* allocation = nullptr;
    size_t bytes = 0;
    bool file = false, copy = false;
    std::vector<uint8_t> protection, fresh;
    // Where memory comes on demand, per page: 0 none, 1 always had it, 2 got it on demand. Empty: all are 1.
    std::vector<uint8_t> backed;
};
std::mutex storage_lock;
std::map<uintptr_t, Region> regions;
AdrMemMapStats statistics{ADR_MEMMAP_VERSION};
size_t live_bytes = 0;
DWORD on_demand_thread = 0;  // whose new anonymous mappings are addresses only (androdos_art_maps_on_demand)
int reject(int error) { errno = error; return -1; }
void* failed(int error) { errno = error; return MAP_FAILED; }
bool protection_valid(int protection) {
    return protection == 0 || protection == PROT_READ ||
        protection == (PROT_READ | PROT_WRITE) || protection == (PROT_READ | PROT_EXEC);
}
DWORD native_protection(int protection, bool file = false, bool copy = false) {
    if (protection == 0) return PAGE_NOACCESS;
    if (protection & PROT_EXEC) return PAGE_EXECUTE_READ;
    if (protection & PROT_WRITE) return file && copy ? PAGE_WRITECOPY : PAGE_READWRITE;
    return PAGE_READONLY;
}
auto containing(uintptr_t address, size_t bytes) {
    auto it = regions.upper_bound(address);
    if (it == regions.begin()) return regions.end();
    --it;
    const auto offset = address - it->first;
    if (offset >= it->second.bytes || bytes > it->second.bytes - offset) return regions.end();
    return it;
}
bool live_range(const Region& region, size_t first, size_t count) {
    for (size_t i = first; i < first + count; ++i) if (region.protection[i] == unmapped) return false;
    return true;
}
void* low_allocate(size_t bytes, DWORD type, DWORD protection, HANDLE mapping, DWORD view_access, uint64_t offset) {
    SYSTEM_INFO system{}; GetSystemInfo(&system);
    const uintptr_t granularity = system.dwAllocationGranularity;
    constexpr uintptr_t ceiling = UINT64_C(0xffff0000);
    uintptr_t cursor = granularity;
    for (unsigned attempt = 0; attempt < 65536 && cursor < ceiling; ++attempt) {
        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(reinterpret_cast<void*>(cursor), &info, sizeof(info)) != sizeof(info)) break;
        const auto base = reinterpret_cast<uintptr_t>(info.BaseAddress);
        if (info.RegionSize > UINTPTR_MAX - base || base + info.RegionSize <= cursor) break;
        const auto next = base + info.RegionSize;
        const auto end = std::min(next, ceiling);
        const auto first = (cursor + granularity - 1) & ~(granularity - 1);
        if (info.State == MEM_FREE && first < end && bytes <= end - first) {
            void* value = mapping
                ? MapViewOfFileEx(mapping, view_access, static_cast<DWORD>(offset >> 32), static_cast<DWORD>(offset), bytes, reinterpret_cast<void*>(first))
                : VirtualAlloc(reinterpret_cast<void*>(first), bytes, type, protection);
            if (value) return value;
            if (GetLastError() != ERROR_INVALID_ADDRESS) break;
            cursor = first + granularity;
        } else cursor = next;
    }
    return nullptr;
}
// Windows' protection of the pages [first, first + count) that have memory.
bool protect_backed(uintptr_t base, const Region& region, size_t first, size_t count, DWORD protection) {
    DWORD old = 0;
    if (region.backed.empty()) return VirtualProtect(reinterpret_cast<void*>(base + first * page_size), count * page_size, protection, &old) != FALSE;
    for (size_t at = first; at < first + count;) {
        size_t end = at + 1;
        while (end < first + count && (region.backed[end] != 0) == (region.backed[at] != 0)) ++end;
        if (region.backed[at] && !VirtualProtect(reinterpret_cast<void*>(base + at * page_size), (end - at) * page_size, protection, &old)) return false;
        at = end;
    }
    return true;
}
int protect_locked(uintptr_t address, size_t bytes, int protection) {
    auto it = containing(address, bytes);
    if (it == regions.end()) return reject(EINVAL);
    auto& region = it->second;
    const auto first = (address - it->first) / page_size, count = bytes / page_size;
    if (!live_range(region, first, count)) return reject(EINVAL);
    if (region.file && (protection & PROT_EXEC)) return reject(ENOTSUP);
    if (region.file && !region.copy && (protection & PROT_WRITE)) return reject(EACCES);  // as Linux: a shared view of a file read only
    DWORD old = 0;
    // Code only where there is memory. The rest of the mapping may be on demand: in the boot image's range the vdex files are, beside the oat files' code.
    if (!region.backed.empty() && (protection & PROT_EXEC) &&
        std::find(region.backed.begin() + first, region.backed.begin() + first + count, 0) != region.backed.begin() + first + count) return reject(ENOTSUP);
    if (!protect_backed(it->first, region, first, count, native_protection(protection, region.file, region.copy))) return reject(EACCES);
    if ((protection & PROT_EXEC) && !FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(address), bytes)) {
        if (!VirtualProtect(reinterpret_cast<void*>(address), bytes, PAGE_NOACCESS, &old)) std::terminate();
        std::fill_n(region.protection.begin() + first, count, 0);
        return reject(EIO);
    }
    std::fill_n(region.protection.begin() + first, count, static_cast<uint8_t>(protection));
    if (protection != 0) std::fill_n(region.fresh.begin() + first, count, 0);
    ++statistics.protects;
    return 0;
}
}
extern "C" int androdos_art_mprotect(void* start, size_t bytes, int protection) {
    const auto address = reinterpret_cast<uintptr_t>(start);
    if (!bytes || (address & (page_size - 1)) || (bytes & (page_size - 1))) return reject(EINVAL);
    if (!protection_valid(protection)) return reject(EACCES);
    std::lock_guard lock(storage_lock);
    return protect_locked(address, bytes, protection);
}
extern "C" __declspec(dllexport) void AndroDosMemMapReadStats(AdrMemMapStats* out) {
    std::lock_guard lock(storage_lock);
    *out = statistics;
    out->live_regions = regions.size();
    out->live_pages = 0;
    for (const auto& [address, region] : regions) {
        (void)address;
        for (const auto permission : region.protection) out->live_pages += permission != unmapped;
    }
}
namespace art {
void MemMap::TargetMMapInit() {
    SYSTEM_INFO system{}; GetSystemInfo(&system);
    if (system.dwPageSize != page_size || system.dwAllocationGranularity != 65536) std::abort();
}
static void* map_storage(void* start, size_t bytes, int protection, int flags, int fd, off_t offset) {
    const auto address = reinterpret_cast<uintptr_t>(start);
    if (!bytes || bytes > budget || (bytes & (page_size - 1)) || (address & (page_size - 1)) || offset < 0) return failed(EINVAL);
    if (!protection_valid(protection)) return failed(EACCES);
    constexpr int known = MAP_PRIVATE | MAP_SHARED | MAP_ANONYMOUS | MAP_FIXED | ANDRODOS_MAP_LOW4G;
    if (flags & ~known) return failed(ENOTSUP);
    // Shared only to read a file: every app that reads it has the same pages, and they count for none of them. A private
    // view counts whole for the app at once, since each of its pages could be written.
    const bool shared = (flags & (MAP_PRIVATE | MAP_SHARED)) == MAP_SHARED;
    if (shared ? (flags & (MAP_ANONYMOUS | MAP_FIXED)) || protection != PROT_READ : !(flags & MAP_PRIVATE) || (flags & MAP_SHARED)) return failed(ENOTSUP);
    const bool low = (flags & ANDRODOS_MAP_LOW4G) != 0;
    if (low && (address >= UINT64_C(0x100000000) || bytes >= UINT64_C(0x100000000) - address)) return failed(EINVAL);
    std::lock_guard lock(storage_lock);
    if (flags & MAP_FIXED) {
        if (!(flags & MAP_ANONYMOUS) || !start || fd != -1 || offset != 0) return failed(ENOTSUP);
        auto it = containing(address, bytes);
        if (it == regions.end() || it->second.file) return failed(ENOTSUP);
        auto& region = it->second;
        const auto first = (address - it->first) / page_size, count = bytes / page_size;
        // Only transfer untouched PROT_NONE reservation pages. Replacing live
        // mappings would promise Linux MAP_FIXED atomicity that Windows lacks.
        for (size_t i = first; i < first + count; ++i)
            if (region.protection[i] != 0 || !region.fresh[i]) return failed(ENOTSUP);
        if (protect_locked(address, bytes, protection) != 0) return MAP_FAILED;
        ++statistics.reservation_splits;
        return start;
    }
    if (regions.size() >= ANDRODOS_MEMMAP_MAX_REGIONS || bytes > budget - live_bytes) return failed(ENOMEM);
    Region region;
    region.bytes = bytes;
    region.protection.assign(bytes / page_size, static_cast<uint8_t>(protection));
    region.fresh.assign(bytes / page_size, static_cast<uint8_t>(protection == 0));
    void* actual = nullptr;
    if (flags & MAP_ANONYMOUS) {
        if (fd != -1 || offset != 0) return failed(EINVAL);
        const bool on_demand = on_demand_thread == GetCurrentThreadId() && !(protection & PROT_EXEC);
        const DWORD type = on_demand ? MEM_RESERVE : MEM_RESERVE | MEM_COMMIT;
        if (on_demand) {
            region.backed.assign(bytes / page_size, 0);
            std::fill(region.fresh.begin(), region.fresh.end(), 0);
        }
        if (start) {
            if (address & 65535) return failed(EINVAL);
            actual = VirtualAlloc(start, bytes, type, native_protection(protection));
        } else actual = low ? low_allocate(bytes, type, native_protection(protection), nullptr, 0, 0)
                           : VirtualAlloc(nullptr, bytes, type, native_protection(protection));
        if (!actual) return failed(ENOMEM);
        region.allocation = actual;
    } else {
        if (fd < 0 || (static_cast<uint64_t>(offset) & (page_size - 1)) || (protection & PROT_EXEC)) return failed(EINVAL);
        const auto file = reinterpret_cast<HANDLE>(_get_osfhandle(fd));
        LARGE_INTEGER size{};
        if (file == INVALID_HANDLE_VALUE || !GetFileSizeEx(file, &size) || size.QuadPart <= offset) return failed(EINVAL);
        const auto remaining = static_cast<uint64_t>(size.QuadPart) - static_cast<uint64_t>(offset);
        if (remaining > UINT64_MAX - page_size || bytes > ((remaining + page_size - 1) & ~(page_size - 1))) return failed(EINVAL);
        const auto padding = static_cast<size_t>(offset & 65535);
        const auto map_offset = static_cast<uint64_t>(offset) - padding;
        const auto map_bytes = padding + static_cast<size_t>(std::min<uint64_t>(bytes, remaining));
        if (start && (address < padding || ((address - padding) & 65535))) return failed(EINVAL);
        HANDLE mapping = CreateFileMappingW(file, nullptr, shared ? PAGE_READONLY : PAGE_WRITECOPY, 0, 0, nullptr);
        const DWORD access = shared ? FILE_MAP_READ : FILE_MAP_COPY;
        if (!mapping) return failed(EACCES);
        void* view = start
            ? MapViewOfFileEx(mapping, access, static_cast<DWORD>(map_offset >> 32), static_cast<DWORD>(map_offset), map_bytes, reinterpret_cast<void*>(address - padding))
            : low ? low_allocate(map_bytes, 0, 0, mapping, access, map_offset)
                  : MapViewOfFile(mapping, access, static_cast<DWORD>(map_offset >> 32), static_cast<DWORD>(map_offset), map_bytes);
        CloseHandle(mapping);
        if (!view) return failed(ENOMEM);
        actual = static_cast<uint8_t*>(view) + padding;
        region.allocation = view; region.file = true; region.copy = !shared;
        DWORD old = 0;
        if (!VirtualProtect(actual, bytes, native_protection(protection, true, !shared), &old)) {
            UnmapViewOfFile(view); return failed(EACCES);
        }
    }
    const auto base = reinterpret_cast<uintptr_t>(actual);
    if (low && (base < 65536 || bytes >= UINT64_C(0x100000000) - base)) {
        if (region.file) UnmapViewOfFile(region.allocation); else VirtualFree(region.allocation, 0, MEM_RELEASE);
        return failed(EIO);
    }
    try { regions.emplace(base, std::move(region)); }
    catch (...) {
        if (region.file) UnmapViewOfFile(region.allocation); else VirtualFree(region.allocation, 0, MEM_RELEASE);
        throw;
    }
    live_bytes += bytes;
    if (flags & MAP_ANONYMOUS) ++statistics.anonymous_maps; else ++statistics.file_maps;
    if (low) statistics.low_highest_end = std::max<uint64_t>(statistics.low_highest_end, base + bytes);
    return actual;
}
static int unmap_storage(void* start, size_t bytes) {
    const auto address = reinterpret_cast<uintptr_t>(start);
    if (!bytes || (address & (page_size - 1)) || (bytes & (page_size - 1))) return reject(EINVAL);
    std::lock_guard lock(storage_lock);
    auto it = containing(address, bytes);
    if (it == regions.end()) return reject(EINVAL);
    auto& region = it->second;
    const auto first = (address - it->first) / page_size, count = bytes / page_size;
    if (!live_range(region, first, count)) return reject(EINVAL);
    size_t remaining = 0;
    for (const auto permission : region.protection) remaining += permission != unmapped;
    if (remaining == count) {
        if (region.file ? !UnmapViewOfFile(region.allocation) : !VirtualFree(region.allocation, 0, MEM_RELEASE)) return reject(EIO);
        live_bytes -= region.bytes; regions.erase(it);
    } else {
        if (region.file) {
            DWORD old = 0;
            if (!VirtualProtect(start, bytes, PAGE_NOACCESS, &old)) return reject(EIO);
        } else if (!VirtualFree(start, bytes, MEM_DECOMMIT)) return reject(EIO);
        std::fill_n(region.protection.begin() + first, count, unmapped);
        std::fill_n(region.fresh.begin() + first, count, 0);
    }
    ++statistics.releases;
    return 0;
}
void* MemMap::TargetMMap(void* start, size_t bytes, int protection, int flags, int fd, off_t offset) {
    return map_storage(start, bytes, protection, flags, fd, offset);
}
int MemMap::TargetMUnmap(void* start, size_t bytes) {
    return unmap_storage(start, bytes);
}

}

extern "C" void AndroDosMemMapSetProof(uint64_t checks, uint64_t rounds) {
    std::lock_guard lock(storage_lock);
    statistics.checks = checks;
    statistics.worker_rounds = rounds;
    statistics.passed = 1;
}

namespace {
bool rounded_size(size_t bytes, size_t* rounded) {
    if (bytes > SIZE_MAX - (page_size - 1)) return false;
    *rounded = (bytes + page_size - 1) & ~(page_size - 1);
    return true;
}
}
extern "C" void* androdos_art_runtime_mmap(void* start, size_t bytes, int protection,
                                          int flags, int fd, off_t offset) {
    size_t rounded = 0;
    if (bytes == 0 || !rounded_size(bytes, &rounded)) return failed(EINVAL);
    try {
        return art::map_storage(start, rounded, protection, flags, fd, offset);
    } catch (const std::bad_alloc&) {
        return failed(ENOMEM);
    }
}
extern "C" int androdos_art_runtime_munmap(void* start, size_t bytes) {
    size_t rounded = 0;
    if (bytes == 0 || !rounded_size(bytes, &rounded)) return reject(EINVAL);
    return art::unmap_storage(start, rounded);
}
extern "C" int androdos_art_runtime_mprotect(void* start, size_t bytes, int protection) {
    if (reinterpret_cast<uintptr_t>(start) & (page_size - 1)) return reject(EINVAL);
    if (bytes == 0) return 0;
    size_t rounded = 0;
    if (!rounded_size(bytes, &rounded)) return reject(EINVAL);
    return androdos_art_mprotect(start, rounded, protection);
}
extern "C" int androdos_art_runtime_madvise(void* start, size_t bytes, int advice) {
    const auto address = reinterpret_cast<uintptr_t>(start);
    if (address & (page_size - 1)) return reject(EINVAL);
    if (advice != ANDRODOS_MADV_DONTNEED && advice != ANDRODOS_MADV_FREE &&
        advice != ANDRODOS_MADV_WILLNEED) return reject(ENOTSUP);
    if (bytes == 0) return 0;
    size_t rounded = 0;
    if (!rounded_size(bytes, &rounded)) return reject(EINVAL);
    std::lock_guard lock(storage_lock);
    auto it = containing(address, rounded);
    if (it == regions.end()) return reject(EINVAL);
    auto& region = it->second;
    const auto first = (address - it->first) / page_size, count = rounded / page_size;
    if (!live_range(region, first, count)) return reject(EINVAL);
    if (advice == ANDRODOS_MADV_WILLNEED) {
        WIN32_MEMORY_RANGE_ENTRY range{start, rounded};
        return PrefetchVirtualMemory(GetCurrentProcess(), 1, &range, 0) ? 0 : reject(EIO);
    }
    if (region.file) return reject(ENOTSUP);
    for (size_t i = first; i < first + count; ++i) {
        if (region.protection[i] & PROT_EXEC) return reject(EACCES);
    }
    // Decommit/recommit preserves the reservation and returns genuinely zeroed
    // anonymous pages. Windows MEM_RESET alone would not guarantee zero data.
    if (!VirtualFree(start, rounded, MEM_DECOMMIT)) return reject(EIO);
    if (!region.backed.empty()) {
        // What came on demand is asked for again before it is used.
        for (size_t i = first; i < first + count; ++i) if (region.backed[i] == 2) region.backed[i] = 0;
        if (std::find(region.backed.begin() + first, region.backed.begin() + first + count, 1) == region.backed.begin() + first + count) return 0;
        if (std::find(region.backed.begin() + first, region.backed.begin() + first + count, 0) != region.backed.begin() + first + count) std::terminate();  // nobody mixes the two in one call
    }
    if (VirtualAlloc(start, rounded, MEM_COMMIT, PAGE_READWRITE) != start) {
        std::fill_n(region.protection.begin() + first, count, 0);
        std::fill_n(region.fresh.begin() + first, count, 0);
        return reject(ENOMEM);
    }
    for (size_t at = first; at < first + count;) {
        const auto protection = region.protection[at];
        size_t end = at + 1;
        while (end < first + count && region.protection[end] == protection) ++end;
        DWORD old = 0;
        if (!VirtualProtect(reinterpret_cast<void*>(it->first + at * page_size),
                            (end - at) * page_size, native_protection(protection), &old)) {
            if (!VirtualProtect(start, rounded, PAGE_NOACCESS, &old)) std::terminate();
            std::fill_n(region.protection.begin() + first, count, 0);
            std::fill_n(region.fresh.begin() + first, count, 0);
            return reject(EIO);
        }
        at = end;
    }
    return 0;
}
extern "C" void androdos_art_maps_on_demand(bool on) {
    std::lock_guard lock(storage_lock);
    on_demand_thread = on ? GetCurrentThreadId() : 0;
}
extern "C" int androdos_art_on_demand(void* start, size_t bytes) {
    const auto address = reinterpret_cast<uintptr_t>(start);
    if (!bytes || (address & (page_size - 1)) || (bytes & (page_size - 1))) return reject(EINVAL);
    std::lock_guard lock(storage_lock);
    const auto it = containing(address, bytes);
    if (it == regions.end() || it->second.file) return reject(EINVAL);
    auto& region = it->second;
    const auto first = (address - it->first) / page_size, count = bytes / page_size;
    if (!live_range(region, first, count)) return reject(EINVAL);
    if (region.backed.empty()) {
        try { region.backed.assign(region.bytes / page_size, 1); } catch (const std::bad_alloc&) { return reject(ENOMEM); }
    }
    if (!VirtualFree(start, bytes, MEM_DECOMMIT)) return reject(EIO);
    std::fill_n(region.backed.begin() + first, count, 0);
    std::fill_n(region.fresh.begin() + first, count, 0);
    return 0;
}
extern "C" int androdos_art_backed(void* start, size_t bytes) {
    const auto address = reinterpret_cast<uintptr_t>(start);
    if (!bytes || (address & (page_size - 1)) || (bytes & (page_size - 1))) return reject(EINVAL);
    std::lock_guard lock(storage_lock);
    const auto it = containing(address, bytes);
    if (it == regions.end()) return reject(EINVAL);
    auto& region = it->second;
    const auto first = (address - it->first) / page_size, count = bytes / page_size;
    if (!live_range(region, first, count)) return reject(EINVAL);
    if (region.backed.empty()) return 0;
    for (size_t at = first; at < first + count;) {
        size_t end = at + 1;
        while (end < first + count && (region.backed[end] != 0) == (region.backed[at] != 0) && region.protection[end] == region.protection[at]) ++end;
        if (!region.backed[at]) {
            if (!VirtualAlloc(reinterpret_cast<void*>(it->first + at * page_size), (end - at) * page_size, MEM_COMMIT, native_protection(region.protection[at])))
                return reject(ENOMEM);  // the PC has no more: the pages before stay, and count
            std::fill(region.backed.begin() + at, region.backed.begin() + end, 2);
        }
        at = end;
    }
    return 0;
}
