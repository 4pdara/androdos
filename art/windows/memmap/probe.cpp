#include "base/mem_map.h"
#include "base/mman.h"
#include "base/logging.h"
#include "memmap_abi.h"
#include "port.h"
#include <windows.h>
#ifdef ERROR
#undef ERROR
#endif
#ifdef ZeroMemory
#undef ZeroMemory
#endif
#include <winioctl.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <atomic>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>
extern "C" void AndroDosMemMapReadStats(AdrMemMapStats*);
extern "C" void AndroDosMemMapSetProof(uint64_t checks, uint64_t rounds);
namespace {
std::atomic<uint64_t> checks{0};
void require(bool ok, const char* context) {
    if (!ok) throw std::runtime_error(context);
    ++checks;
}
art::MemMap allocate(size_t bytes, int protection, bool low = true) {
    std::string error;
    auto result = art::MemMap::MapAnonymous("AndroDos original ART", bytes, protection, low, &error);
    if (!result.IsValid()) throw std::runtime_error(error);
    require(result.Size() == bytes, "original MemMap size");
    if (low) require(reinterpret_cast<uintptr_t>(result.BaseEnd()) < UINT64_C(0x100000000), "full low range");
    return result;
}
void verify_os(void* address, DWORD expected, DWORD state = MEM_COMMIT) {
    MEMORY_BASIC_INFORMATION actual{};
    require(VirtualQuery(address, &actual, sizeof(actual)) == sizeof(actual), "VirtualQuery");
    require(actual.State == state, "actual Windows allocation state");
    if (state == MEM_COMMIT) require(actual.Protect == expected, "actual Windows protection");
}
void memory_checks() {
    static_assert(sizeof(void*) == 8 && sizeof(long) == 4, "Native Windows x64 LLP64");
    static_assert(sizeof(off_t) == 8, "64-bit ART file offsets");
    art::MemMap::Init();
    require(art::MemMap::IsInitialized(), "original MemMap initialized");
    std::string error;
    require(!art::MemMap::MapAnonymous("empty", 0, PROT_READ, true, &error).IsValid() && !error.empty(), "empty map rejected");
    {
        auto map = allocate(4096 + 17, PROT_READ | PROT_WRITE);
        require(map.BaseSize() == 8192, "original page rounding");
        for (size_t i = 0; i < map.Size(); ++i) require(map.Begin()[i] == 0, "zero anonymous bytes");
        map.Begin()[0] = 11; map.Begin()[map.Size() - 1] = 19;
        require(map.Protect(PROT_READ), "original Protect read-only");
        verify_os(map.Begin(), PAGE_READONLY);
        require(!map.Protect(PROT_READ | PROT_WRITE | PROT_EXEC), "W+X rejected");
        require(map.GetProtect() == PROT_READ && map.Begin()[0] == 11, "failed Protect preserves state");
        verify_os(map.Begin(), PAGE_READONLY);
        require(map.Protect(PROT_NONE), "original Protect no-access");
        verify_os(map.Begin(), PAGE_NOACCESS);
        require(map.Protect(PROT_READ | PROT_WRITE), "original Protect writable");
        require(map.Begin()[0] == 11 && map.Begin()[map.Size() - 1] == 19, "protection preserves bytes");
        auto* released_tail = map.Begin() + 4096;
        map.SetSize(4096);
        require(map.Size() == 4096 && map.BaseSize() == 4096, "original SetSize");
        verify_os(released_tail, 0, MEM_RESERVE);
        map.FillWithZero(false);
        require(map.Begin()[0] == 0 && map.Begin()[4095] == 0, "original FillWithZero");
    }
    {
        auto reservation = allocate(65536, PROT_NONE);
        auto* original_base = reservation.Begin();
        auto part = art::MemMap::MapAnonymous("owned reservation prefix", 8192, PROT_READ | PROT_WRITE, true, &reservation, &error);
        require(part.IsValid() && part.Begin() == original_base, "original reservation transfer");
        require(reservation.Begin() == original_base + 8192 && reservation.Size() == 57344, "original reservation remainder");
        part.Begin()[0] = 77;
        auto moved = std::move(part);
        require(!part.IsValid() && moved.Begin()[0] == 77, "original move ownership");
        reservation.Reset();
        require(moved.Begin()[0] == 77, "reservation cleanup retains transferred pages");
        moved.Reset();
        verify_os(original_base, 0, MEM_FREE);
    }
    {
        auto aligned = art::MemMap::MapAnonymousAligned("aligned", 8192, PROT_READ | PROT_WRITE, true, 131072, &error);
        require(aligned.IsValid() && (reinterpret_cast<uintptr_t>(aligned.Begin()) & 131071) == 0, "original aligned map");
        require(aligned.Size() == 8192 && aligned.BaseSize() == 8192, "original alignment trims");
        aligned.Begin()[8191] = 42;
        require(aligned.Begin()[8191] == 42, "aligned tail writable");
    }
    {
        auto source = allocate(4096, PROT_READ | PROT_WRITE);
        auto destination = allocate(4096, PROT_READ | PROT_WRITE);
        source.Begin()[0] = 13; destination.Begin()[0] = 17;
        require(!destination.ReplaceWith(&source, &error) && !error.empty(), "unsupported atomic replacement fails");
        require(source.IsValid() && destination.IsValid() && source.Begin()[0] == 13 && destination.Begin()[0] == 17, "failed replace preserves ownership");
        // MAP_FIXED may transfer untouched reservations, never replace live data.
        auto rejected = art::MemMap::MapAnonymous("forbidden live reuse", source.Begin(), 4096, PROT_READ | PROT_WRITE,
            true, true, nullptr, &error);
        require(!rejected.IsValid() && source.Begin()[0] == 13, "live replacement rejected without data loss");
    }
    {
        auto heap = allocate(64 * 1024 * 1024, PROT_READ | PROT_WRITE);
        require(heap.Begin()[0] == 0 && heap.Begin()[heap.Size() - 1] == 0, "real 64MiB anonymous heap");
        heap.Begin()[0] = 71; heap.Begin()[heap.Size() - 1] = 73;
        require(heap.Begin()[0] == 71 && heap.Begin()[heap.Size() - 1] == 73, "large heap endpoints");
        auto denied = art::MemMap::MapAnonymous("byte budget", ANDRODOS_MEMMAP_BUDGET_BYTES + 4096, PROT_READ, true, &error);
        require(!denied.IsValid(), "oversize mapping rejected before allocation");
    }
    {
        auto code = allocate(4096, PROT_READ | PROT_WRITE);
        const uint8_t instructions[] = {0xb8, 42, 0, 0, 0, 0xc3}; // x64: mov eax,42; ret
        std::memcpy(code.Begin(), instructions, sizeof(instructions));
        require(code.Protect(PROT_READ | PROT_EXEC), "original Protect executable");
        verify_os(code.Begin(), PAGE_EXECUTE_READ);
        const auto function = reinterpret_cast<unsigned (*)()>(code.Begin());
        require(function() == 42, "execute published native code after cache flush");
        require(!code.Protect(PROT_READ | PROT_WRITE | PROT_EXEC), "executable mapping never becomes W+X");
        verify_os(code.Begin(), PAGE_EXECUTE_READ);
    }
    {
        void* foreign = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        require(foreign != nullptr, "allocate foreign ownership control");
        {
            auto placeholder = art::MemMap::MapPlaceholder("foreign allocation", static_cast<uint8_t*>(foreign), 4096);
            require(!placeholder.Protect(PROT_READ), "provider refuses foreign mapping");
            verify_os(foreign, PAGE_READWRITE);
        }
        verify_os(foreign, PAGE_READWRITE);
        require(VirtualFree(foreign, 0, MEM_RELEASE), "foreign owner retains release authority");
    }
    {
        std::vector<art::MemMap> limited;
        // Fill the ledger to its region quota (no other probe region is live here).
        AdrMemMapStats before{};
        AndroDosMemMapReadStats(&before);
        limited.reserve(ANDRODOS_MEMMAP_MAX_REGIONS);
        for (size_t i = before.live_regions; i < ANDRODOS_MEMMAP_MAX_REGIONS; ++i) limited.push_back(allocate(4096, PROT_READ));
        auto denied = art::MemMap::MapAnonymous("region limit", 4096, PROT_READ, true, &error);
        require(!denied.IsValid() && !error.empty(), "native region budget enforced");
    }
    std::atomic<unsigned> errors{0};
    std::vector<std::thread> threads;
    for (unsigned worker = 0; worker < 4; ++worker) threads.emplace_back([&] {
        try {
            for (unsigned round = 0; round < 64; ++round) {
                auto map = allocate(8192, PROT_READ | PROT_WRITE);
                map.Begin()[0] = 37; map.Begin()[8191] = 39;
                require(map.Protect(PROT_READ) && map.Begin()[0] == 37 && map.Begin()[8191] == 39, "concurrent original MemMap");
            }
        } catch (...) { ++errors; }
    });
    for (auto& thread : threads) thread.join();
    require(errors == 0, "all original MemMap workers completed");
    AdrMemMapStats stats{};
    AndroDosMemMapReadStats(&stats);
    require(stats.live_regions == 0 && stats.live_pages == 0, "real native memory fully released");
    require(stats.reservation_splits == 1 && stats.anonymous_maps >= 261, "actual backend operations");
    art::MemMap::Shutdown();
    require(!art::MemMap::IsInitialized(), "original MemMap shutdown");
    AndroDosMemMapSetProof(checks.load(), 256);
}
}
extern "C" __declspec(dllexport) int64_t AndroDosMemMapRunChecks(uint64_t operation) noexcept {
    if (operation > 2) return -22;
    try {
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
        if (operation) {
            art::MemMap::Init();
            auto map = allocate(4096, PROT_READ | PROT_WRITE);
            auto* address = map.Begin();
            if (operation == 1) require(map.Protect(PROT_READ), "fault case Protect"); else map.Reset();
            *static_cast<volatile uint8_t*>(address) = 42;
            return -5;
        }
        static std::atomic<bool> started{false};
        if (started.exchange(true)) return -16;
        memory_checks();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return -5;
    } catch (...) { return -5; }
}

#ifdef ANDRODOS_MEMMAP_EXE
namespace {
void file_checks(const wchar_t* name) {
    struct File {
        int fd;
        const wchar_t* path;
        ~File() { if (fd >= 0) { _close(fd); DeleteFileW(path); } }
    } file{_wopen(name, _O_RDWR | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE), name};
    require(file.fd >= 0, "create exclusive test file");
    std::vector<uint8_t> bytes(131072);
    for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<uint8_t>((i * 7 + 3) % 251);
    require(_write(file.fd, bytes.data(), static_cast<unsigned>(bytes.size())) == static_cast<int>(bytes.size()), "write file fixture");
    art::MemMap::Init();
    std::string error;
    {
        auto map = art::MemMap::MapFile(9000, PROT_READ, MAP_PRIVATE, file.fd, 65536 + 4099, true, "private fixture", &error);
        require(map.IsValid(), error.c_str());
        require(map.Size() == 9000 && map.Begin()[0] == bytes[65536 + 4099] && map.Begin()[8999] == bytes[65536 + 4099 + 8999], "4KiB file offset within 64KiB Windows granularity");
        verify_os(map.Begin(), PAGE_READONLY);
        require(map.Protect(PROT_READ | PROT_WRITE), "private file writable copy");
        map.Begin()[0] = 255;
        require(_lseeki64(file.fd, 65536 + 4099, SEEK_SET) == 65536 + 4099, "seek original file");
        uint8_t actual = 0;
        require(_read(file.fd, &actual, 1) == 1 && actual == bytes[65536 + 4099], "COW never modifies original file");
        require(map.Begin()[0] == 255, "COW page retains private value");
    }
    {
        auto denied = art::MemMap::MapFile(4096, PROT_READ | PROT_WRITE, MAP_SHARED, file.fd, 0, true, "unsupported shared view", &error);
        require(!denied.IsValid(), "shared file mapping explicitly rejected");
    }
    DWORD before = 0, after = 0;
    require(GetProcessHandleCount(GetCurrentProcess(), &before), "initial native handle count");
    for (unsigned i = 0; i < 200; ++i) {
        auto map = art::MemMap::MapFile(4096, PROT_READ, MAP_PRIVATE, file.fd, 4096, false, "repeat", &error);
        require(map.IsValid() && map.Begin()[0] == bytes[4096], "repeated file mapping");
    }
    require(GetProcessHandleCount(GetCurrentProcess(), &after) && before == after, "mapping handles fully closed");
    const auto handle = reinterpret_cast<HANDLE>(_get_osfhandle(file.fd));
    DWORD returned = 0;
    require(DeviceIoControl(handle, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &returned, nullptr), "sparse high-offset fixture");
    const int64_t high = INT64_C(0x100000000) + 4099;
    require(_lseeki64(file.fd, high, SEEK_SET) == high, "64-bit file seek");
    uint8_t marker = 43;
    require(_write(file.fd, &marker, 1) == 1, "write high-offset byte");
    {
        auto map = art::MemMap::MapFile(1, PROT_READ, MAP_PRIVATE, file.fd, static_cast<off_t>(high), true, "above 4GiB file offset", &error);
        require(map.IsValid() && map.Begin()[0] == marker, "original ART 64-bit offset");
    }
    AdrMemMapStats stats{};
    AndroDosMemMapReadStats(&stats);
    require(stats.file_maps == 202 && stats.live_regions == 0 && stats.live_pages == 0, "all native file views released");
    art::MemMap::Shutdown();
    AndroDosMemMapSetProof(checks.load(), 256);
}
}
extern "C" void AndroDosMemMapEnableStderr();
int wmain(int argc, wchar_t** argv) {
    AndroDosMemMapEnableStderr();
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (argc == 2 && !wcscmp(argv[1], L"--fault-readonly")) return static_cast<int>(AndroDosMemMapRunChecks(1));
    if (argc == 2 && !wcscmp(argv[1], L"--fault-freed")) return static_cast<int>(AndroDosMemMapRunChecks(2));
    if (argc == 2 && !wcscmp(argv[1], L"--fatal-check")) { CHECK(false) << "original fatal check"; }
    if (argc != 1 && !(argc == 3 && !wcscmp(argv[1], L"--files"))) return 2;
    try {
        if (AndroDosMemMapRunChecks(0) != 0) return 1;
        if (argc == 3 && !wcscmp(argv[1], L"--files")) file_checks(argv[2]);
        AdrMemMapStats stats{}; AndroDosMemMapReadStats(&stats);
        require(stats.version == ADR_MEMMAP_VERSION && stats.passed == 1, "native proof ABI");
        std::cout << "{\"passed\":true,\"original_art_memmap\":true,\"art_vm\":false,\"java_executed\":false,"
            << "\"checks\":" << stats.checks << ",\"worker_rounds\":" << stats.worker_rounds
            << ",\"anonymous_maps\":" << stats.anonymous_maps << ",\"file_maps\":" << stats.file_maps
            << ",\"reservation_splits\":" << stats.reservation_splits << ",\"low_highest_end\":" << stats.low_highest_end
            << ",\"live_regions\":" << stats.live_regions << ",\"live_pages\":" << stats.live_pages << "}\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << std::endl; return 1; }
}
#endif
