#include "palette.hpp"
#include "elf.hpp"
#include <array>
#include <filesystem>

namespace androdos {
PaletteBridge::PaletteBridge() {
    std::array<wchar_t, 32768> buffer{};
    const auto n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (n == 0 || n >= buffer.size()) throw ElfError("Cannot resolve palette client directory");
    const auto path = std::filesystem::path(buffer.data()).parent_path() / L"AndroDos.ArtPalette.Client.dll";
    const auto attr = GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0)
        throw ElfError("Missing trusted adjacent palette client");
    module_ = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module_) throw ElfError("Cannot load trusted palette client: " + std::to_string(GetLastError()));
    try {
        call_ = reinterpret_cast<Call>(reinterpret_cast<void*>(GetProcAddress(module_, "AndroDosPaletteCall")));
        exit_ = reinterpret_cast<Exit>(reinterpret_cast<void*>(GetProcAddress(module_, "AndroDosPaletteThreadExit")));
        read_ = reinterpret_cast<Read>(reinterpret_cast<void*>(GetProcAddress(module_, "AndroDosPaletteReadStats")));
        if (!call_ || !exit_ || !read_ || stats().version != ADR_PALETTE_VERSION) throw ElfError("Invalid palette client bridge ABI");
    } catch (...) { FreeLibrary(module_); module_ = nullptr; throw; }
}
PaletteBridge::~PaletteBridge() { if (module_) FreeLibrary(module_); }
AdrPaletteStats PaletteBridge::stats() const {
    AdrPaletteStats value{};
    if (!read_ || read_(&value) != 0) throw ElfError("Cannot read actual palette provider evidence");
    return value;
}
}
