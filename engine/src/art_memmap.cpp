#include "art_memmap.hpp"
#include "elf.hpp"
#include <array>
#include <filesystem>
namespace androdos {
ArtMemMapBridge::ArtMemMapBridge() {
    std::array<wchar_t, 32768> buffer{};
    const auto n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (n == 0 || n >= buffer.size()) throw ElfError("Cannot resolve ART memory provider directory");
    const auto path = std::filesystem::path(buffer.data()).parent_path() / L"AndroDos.ArtMemMap.dll";
    const auto attr = GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0)
        throw ElfError("Missing trusted adjacent ART memory provider");
    module_ = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module_) throw ElfError("Cannot load trusted ART memory provider: " + std::to_string(GetLastError()));
    try {
        call_ = reinterpret_cast<Call>(reinterpret_cast<void*>(GetProcAddress(module_, "AndroDosMemMapRunChecks")));
        read_ = reinterpret_cast<Read>(reinterpret_cast<void*>(GetProcAddress(module_, "AndroDosMemMapReadStats")));
        if (!call_ || !read_ || stats().version != ADR_MEMMAP_VERSION) throw ElfError("Invalid ART memory provider ABI");
    } catch (...) { FreeLibrary(module_); module_ = nullptr; throw; }
}
ArtMemMapBridge::~ArtMemMapBridge() { if (module_) FreeLibrary(module_); }
AdrMemMapStats ArtMemMapBridge::stats() const {
    AdrMemMapStats value{};
    if (!read_) throw ElfError("Cannot read actual ART memory evidence");
    read_(&value);
    return value;
}
}
