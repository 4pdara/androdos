#include "image.hpp"
#include <windows.h>
#include <cstring>

namespace androdos {
struct Image::Mapping {
    const ModuleFile& file;
    uint8_t* base = nullptr;
    size_t size = 0;
    explicit Mapping(const ModuleFile& input) : file(input) {
        size = static_cast<size_t>((file.elf.image_size + 4095) & ~uint64_t(4095));
        base = static_cast<uint8_t*>(VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (!base) throw ElfError("Cannot allocate ELF image");
        for (const auto& s : file.elf.segments) if (s.type == 1 && s.file_size != 0)
            std::memcpy(base + s.address, file.bytes.data() + s.offset, static_cast<size_t>(s.file_size));
    }
    ~Mapping() { if (base) VirtualFree(base, 0, MEM_RELEASE); }
    uint64_t address(const Symbol& symbol) const { return reinterpret_cast<uint64_t>(base) + symbol.value; }
};
Image::Image(const std::filesystem::path& path) : modules_(ModuleSet::read(path)) {
    // Own the metadata for at least as long as its associated mappings.
    const auto& modules = modules_;
#if defined(ANDRODOS_ARM64)
    constexpr uint16_t machine = 183;
    constexpr uint32_t relative = 1027;
#else
    constexpr uint16_t machine = 62;
    constexpr uint32_t relative = 8;
#endif
    if (modules.files[0]->elf.machine != machine) throw ElfError("ELF machine does not match this engine build");
    for (const auto& file : modules.files) mappings_.push_back(std::make_unique<Mapping>(*file));
    loaded_modules = mappings_.size();
    auto resolve = [&](const Mapping& owner, const Symbol& symbol) -> uint64_t {
        if (symbol.section != 0 && (symbol.binding == 0 || symbol.visibility != 0)) return owner.address(symbol);
        for (const auto& mapping : mappings_) {
            const auto& exports = mapping->file.dynamic.exports;
            const auto found = exports.find(symbol.name);
            if (found != exports.end()) return mapping->address(mapping->file.dynamic.symbols[found->second]);
        }
        if (symbol.binding == 2) return 0; // Undefined weak symbol.
        throw ElfError("Unresolved ELF symbol: " + symbol.name);
    };
    // Eagerly bind every library and every PLT slot before invoking guest code.
    for (const auto& mapping : mappings_) {
        for (const auto& r : mapping->file.dynamic.relocations) {
            uint64_t value = 0;
            if (r.type == relative) {
                value = reinterpret_cast<uint64_t>(mapping->base) + r.addend;
                ++relocations;
            } else {
                value = resolve(*mapping, mapping->file.dynamic.symbols[r.symbol]);
                // x86-64 GLOB_DAT / JUMP_SLOT use S; ABS64 and AArch64 use S+A.
                if (machine == 183 || r.type == 1) value += r.addend;
                ++symbol_relocations;
            }
            std::memcpy(mapping->base + r.target, &value, sizeof(value));
        }
    }
    const auto& root = *mappings_[0];
    const auto found = root.file.dynamic.exports.find("androdos_guest_entry");
    if (found == root.file.dynamic.exports.end()) throw ElfError("ELF does not export the experimental probe entry");
    const auto& symbol = root.file.dynamic.symbols[found->second];
    if (symbol.type != 2) throw ElfError("Invalid probe entry symbol");
    entry = root.base + symbol.value;
    // Validate the ENTIRE initializer schedule before allowing any initializer
    // to execute. An invalid later module cannot trigger an earlier callback.
    std::vector<void*> schedule;
    auto append = [&](uint64_t pointer) {
        if (pointer == 0) return;
        bool executable = false;
        for (const auto& mapping : mappings_) {
            const auto base = reinterpret_cast<uint64_t>(mapping->base);
            if (pointer >= base && mapping->file.elf.covers(pointer - base, 1, 1)) { executable = true; break; }
        }
        if (!executable) throw ElfError("Initializer is outside executable segments");
        if (schedule.size() >= 4096) throw ElfError("Too many ELF initializers");
        schedule.push_back(reinterpret_cast<void*>(pointer));
    };
    for (const auto index : modules.initialization_order) {
        const auto& mapping = *mappings_[index]; const auto& d = mapping.file.dynamic;
        if (d.init != 0) append(reinterpret_cast<uint64_t>(mapping.base) + d.init);
        for (uint64_t o = 0; o < d.init_array_size; o += 8) {
            uint64_t pointer = 0;
            std::memcpy(&pointer, mapping.base + d.init_array + o, sizeof(pointer));
            append(pointer);
        }
    }
    for (const auto& mapping : mappings_) {
        DWORD old = 0;
        if (!VirtualProtect(mapping->base, mapping->size, PAGE_NOACCESS, &old)) throw ElfError("Cannot protect ELF holes");
        for (const auto& s : mapping->file.elf.segments) {
            if (s.type != 1 || s.memory_size == 0) continue;
            const auto start = s.address & ~uint64_t(4095);
            const auto end = (s.address + s.memory_size + 4095) & ~uint64_t(4095);
            const DWORD protection = (s.flags & 1) ? PAGE_EXECUTE_READ : (s.flags & 2) ? PAGE_READWRITE : PAGE_READONLY;
            if (!VirtualProtect(mapping->base + start, static_cast<SIZE_T>(end - start), protection, &old))
                throw ElfError("Cannot protect ELF segments");
        }
        for (const auto& s : mapping->file.elf.segments) {
            if (s.type != 0x6474e552 || s.memory_size == 0) continue;
            const auto start = s.address & ~uint64_t(4095), end = s.address + s.memory_size;
            if (!VirtualProtect(mapping->base + start, static_cast<SIZE_T>(end - start), PAGE_READONLY, &old))
                throw ElfError("Cannot protect ELF RELRO");
            relro_pages += static_cast<size_t>((end - start) / 4096);
        }
        if (!FlushInstructionCache(GetCurrentProcess(), mapping->base, mapping->size)) throw ElfError("Cannot flush instruction cache");
    }
    for (auto* initializer : schedule) { invoke_initializer(initializer); ++initializers; }
}
Image::~Image() = default;
}
