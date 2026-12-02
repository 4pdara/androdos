#include "art_dex.hpp"
#include "elf.hpp"
#include <array>
#include <filesystem>
namespace androdos {
ArtDexBridge::ArtDexBridge() {
    std::array<wchar_t, 32768> buffer{};
    const auto n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (n == 0 || n >= buffer.size()) throw ElfError("Cannot resolve ART DEX provider directory");
    const auto path = std::filesystem::path(buffer.data()).parent_path() / L"AndroDos.ArtDex.dll";
    const auto attr = GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0)
        throw ElfError("Missing trusted adjacent ART DEX provider");
    module_ = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module_) throw ElfError("Cannot load trusted ART DEX provider: " + std::to_string(GetLastError()));
    try {
        call_ = reinterpret_cast<Call>(reinterpret_cast<void*>(GetProcAddress(module_, "AndroDosDexRunChecks")));
        read_ = reinterpret_cast<Read>(reinterpret_cast<void*>(GetProcAddress(module_, "AndroDosDexReadStats")));
        if (!call_ || !read_ || stats().version != ADR_DEX_VERSION) throw ElfError("Invalid ART DEX provider ABI");
    } catch (...) { FreeLibrary(module_); module_ = nullptr; throw; }
}
ArtDexBridge::~ArtDexBridge() { if (module_) FreeLibrary(module_); }
AdrDexStats ArtDexBridge::stats() const {
    AdrDexStats value{};
    if (!read_) throw ElfError("Cannot read actual ART DEX evidence");
    read_(&value);
    return value;
}
}
