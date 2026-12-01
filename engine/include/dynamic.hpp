#pragma once
#include "elf.hpp"
#include <filesystem>
#include <memory>
#include <unordered_map>

namespace androdos {
struct Symbol {
    std::string name;
    uint8_t binding, type, visibility;
    uint16_t section;
    uint64_t value, size;
    std::string version, version_library;
};
struct Relocation { uint64_t target, addend; uint32_t type, symbol; };
class DynamicInfo {
public:
    DynamicInfo(std::span<const uint8_t> bytes, const ElfFile& elf, bool native_activity = false);
    std::vector<std::string> needed;
    std::string soname;
    std::vector<Symbol> symbols;
    std::unordered_map<std::string, size_t> exports;
    std::vector<Relocation> relocations;
    uint64_t init = 0, init_array = 0, init_array_size = 0;
    uint64_t symbol_name_bytes = 0;
    static bool safe_library_name(const std::string& name);
};
struct ModuleFile {
    std::string name;
    std::vector<uint8_t> bytes;
    ElfFile elf;
    DynamicInfo dynamic;
    ModuleFile(std::string name, std::vector<uint8_t> data, bool native_activity = false);
};
struct ModuleSet {
    // Root first, then breadth-first DT_NEEDED order: ELF global lookup scope.
    std::vector<std::unique_ptr<ModuleFile>> files;
    std::vector<size_t> initialization_order;
    static ModuleSet read(const std::filesystem::path& root, bool native_activity = false);
};
}
