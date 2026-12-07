// A6 M-c: the JIT code cache as two views of one pagefile section (jit_platform.h).
#include "jit_platform.h"

#include <windows.h>

#include <atomic>
#include <cstring>

namespace art::windows {
namespace {
constexpr size_t kGranularity = 64 * 1024;
constexpr size_t kPage = 4096;
constexpr uint64_t kLow4GiB = UINT64_C(0x100000000);

using VirtualAlloc2Function = PVOID(WINAPI*)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
using MapViewOfFile3Function = PVOID(WINAPI*)(HANDLE, HANDLE, PVOID, ULONG64, SIZE_T, ULONG, ULONG,
                                              MEM_EXTENDED_PARAMETER*, ULONG);

std::atomic<JitCompilerFactory> compiler_factory{nullptr};

bool Fail(std::string* error, const char* what) {
    if (error != nullptr) *error = std::string(what) + " (Windows error " + std::to_string(GetLastError()) + ")";
    return false;
}

DWORD Protection(const void* address) {
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(address, &info, sizeof(info)) != sizeof(info) || info.State != MEM_COMMIT) return 0;
    return info.Protect;
}
}  // namespace

bool CreateJitViews(size_t data_capacity, size_t code_capacity, size_t initial_data, size_t initial_code,
                    JitViews* views, std::string* error) {
    *views = {};
    if (data_capacity == 0 || code_capacity == 0 || data_capacity % kGranularity != 0 ||
        code_capacity % kGranularity != 0 || initial_data > data_capacity || initial_code > code_capacity ||
        data_capacity + code_capacity >= UINT64_C(0x80000000)) {
        if (error != nullptr) *error = "Invalid JIT code cache capacity";
        return false;
    }
    // Placeholders (Windows 10 1803 and later) reserve the low range for both
    // views at once, so no other allocation can take its second half.
    const HMODULE kernelbase = GetModuleHandleW(L"kernelbase.dll");
    const auto allocate = kernelbase == nullptr ? nullptr : reinterpret_cast<VirtualAlloc2Function>(
        reinterpret_cast<void*>(GetProcAddress(kernelbase, "VirtualAlloc2")));
    const auto map = kernelbase == nullptr ? nullptr : reinterpret_cast<MapViewOfFile3Function>(
        reinterpret_cast<void*>(GetProcAddress(kernelbase, "MapViewOfFile3")));
    if (allocate == nullptr || map == nullptr) return Fail(error, "Memory placeholders are unavailable");
    const uint64_t total = static_cast<uint64_t>(data_capacity) + code_capacity;
    // The section allows execution so that one view can be mapped read-execute;
    // each view gets only its own access (FILE_MAP_WRITE never includes execute).
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE,
                                        static_cast<DWORD>(total >> 32), static_cast<DWORD>(total), nullptr);
    if (section == nullptr) return Fail(error, "Cannot create the JIT code cache section");
    MEM_ADDRESS_REQUIREMENTS requirements{};
    requirements.HighestEndingAddress = reinterpret_cast<PVOID>(kLow4GiB - 1);
    MEM_EXTENDED_PARAMETER parameter{};
    parameter.Type = MemExtendedParameterAddressRequirements;
    parameter.Pointer = &requirements;
    auto* low = static_cast<uint8_t*>(allocate(GetCurrentProcess(), nullptr, total, MEM_RESERVE | MEM_RESERVE_PLACEHOLDER,
                                               PAGE_NOACCESS, &parameter, 1));
    if (low == nullptr) {
        CloseHandle(section);
        return Fail(error, "Cannot reserve the JIT code cache below 4 GiB");
    }
    uint8_t* data = nullptr;
    uint8_t* code = nullptr;
    uint8_t* writable = nullptr;
    bool split = false;
    auto cleanup = [&](const char* what) {
        const bool result = Fail(error, what);
        if (writable != nullptr) UnmapViewOfFile(writable);
        if (data != nullptr) UnmapViewOfFile(data); else VirtualFree(low, 0, MEM_RELEASE);
        if (code != nullptr) UnmapViewOfFile(code); else if (split) VirtualFree(low + data_capacity, 0, MEM_RELEASE);
        CloseHandle(section);
        return result;
    };
    if (!VirtualFree(low, data_capacity, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER)) return cleanup("Cannot split the JIT placeholder");
    split = true;
    data = static_cast<uint8_t*>(map(section, GetCurrentProcess(), low, 0, data_capacity, MEM_REPLACE_PLACEHOLDER,
                                     PAGE_READONLY, nullptr, 0));
    if (data == nullptr) return cleanup("Cannot map the read-only JIT data view");
    code = static_cast<uint8_t*>(map(section, GetCurrentProcess(), low + data_capacity, data_capacity, code_capacity,
                                     MEM_REPLACE_PLACEHOLDER, PAGE_EXECUTE_READ, nullptr, 0));
    if (code == nullptr) return cleanup("Cannot map the read-execute JIT code view");
    writable = static_cast<uint8_t*>(MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, static_cast<SIZE_T>(total)));
    if (writable == nullptr) return cleanup("Cannot map the read-write JIT view");
    if (data != low || code != low + data_capacity || reinterpret_cast<uint64_t>(code) + code_capacity > kLow4GiB)
        return cleanup("Unexpected JIT view placement");
    JitViews result{data, code, writable, data_capacity, code_capacity};
    const size_t first_data = initial_data != 0 ? initial_data : kPage;
    const size_t first_code = initial_code != 0 ? initial_code : kPage;
    if (!CommitJitPages(writable, data_capacity, writable, first_data) ||
        !CommitJitPages(writable + data_capacity, code_capacity, writable + data_capacity, first_code))
        return cleanup("Cannot commit the JIT code cache");
    // Self-check: a write through the writable view is seen through the other two
    // views, and the views carry exactly their own protection.
    const uint64_t marker = UINT64_C(0x416e64726f446f73) ^ reinterpret_cast<uint64_t>(code);
    std::memcpy(writable, &marker, sizeof(marker));
    std::memcpy(writable + data_capacity, &marker, sizeof(marker));
    uint64_t seen_data = 0, seen_code = 0;
    std::memcpy(&seen_data, data, sizeof(seen_data));
    std::memcpy(&seen_code, code, sizeof(seen_code));
    std::memset(writable, 0, sizeof(marker));
    std::memset(writable + data_capacity, 0, sizeof(marker));
    if (seen_data != marker || seen_code != marker) return cleanup("The JIT views do not share their pages");
    if (Protection(data) != PAGE_READONLY || Protection(code) != PAGE_EXECUTE_READ ||
        Protection(writable) != PAGE_READWRITE || Protection(writable + data_capacity) != PAGE_READWRITE)
        return cleanup("Unexpected JIT view protection");
    // Nothing changes these protections later: with two views ART never re-protects
    // its code cache (ScopedCodeCacheWrite is a no-op in release builds), and the
    // views are not MemMap ledger regions, so ART's mprotect cannot reach them.
    CloseHandle(section);  // The views keep the section.
    *views = result;
    return true;
}

bool CommitJitPages(const void* view, size_t view_bytes, const void* address, size_t bytes) noexcept {
    if (bytes == 0) return true;
    const auto begin = reinterpret_cast<uintptr_t>(address) & ~(kPage - 1);
    const auto end = (reinterpret_cast<uintptr_t>(address) + bytes + kPage - 1) & ~(kPage - 1);
    const auto base = reinterpret_cast<uintptr_t>(view);
    if (view == nullptr || begin < base || end > base + view_bytes || end <= begin) return false;
    // Committed pages of a SEC_RESERVE section are committed for every view of it.
    return VirtualAlloc(reinterpret_cast<void*>(begin), end - begin, MEM_COMMIT, PAGE_READWRITE) ==
        reinterpret_cast<void*>(begin);
}

bool FlushJitCode(const void* code, size_t bytes) noexcept {
    if (!FlushInstructionCache(GetCurrentProcess(), code, bytes)) return false;
    FlushProcessWriteBuffers();
    return true;
}

void SetJitCompilerFactory(JitCompilerFactory factory) noexcept {
    compiler_factory.store(factory, std::memory_order_release);
}

JitCompilerFactory GetJitCompilerFactory() noexcept {
    return compiler_factory.load(std::memory_order_acquire);
}

}  // namespace art::windows
