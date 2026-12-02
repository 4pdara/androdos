#include "image.hpp"
#include "runtime.hpp"
#include "native_activity.hpp"
#include <windows.h>
#include <cstring>

namespace androdos {
extern "C" void* host_tls_get_addr(const TlsIndex* index) noexcept {
    auto* binding = TlsBinding::current();
    void* result = binding && index ? binding->address(*index) : nullptr;
    if (!result) {
        // Never unwind Windows C++ exceptions across an ELF ABI boundary.
        TerminateProcess(GetCurrentProcess(), 0xe041544c);
        std::terminate();
    }
    return result;
}
#if defined(ANDRODOS_ARM64)
extern "C" void androdos_tlsdesc_resolver();
extern "C" void* host_tlsdesc_address(const uint64_t* descriptor) noexcept {
    return host_tls_get_addr(reinterpret_cast<const TlsIndex*>(descriptor[1]));
}
#else
extern "C" void* guest_tls_get_addr(const TlsIndex* index);
#endif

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
Image::Image(const std::filesystem::path& path, bool native_activity) : modules_(ModuleSet::read(path, native_activity)) {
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
    struct Definition { const Mapping* mapping; const Symbol* symbol; };
    auto resolve = [&](const Mapping& owner, const Symbol& symbol) -> Definition {
        if (symbol.section != 0 && (symbol.binding == 0 || symbol.visibility != 0)) return {&owner, &symbol};
        for (const auto& mapping : mappings_) {
            const auto& exports = mapping->file.dynamic.exports;
            const auto found = exports.find(symbol.name);
            if (found != exports.end()) return {mapping.get(), &mapping->file.dynamic.symbols[found->second]};
        }
        if (symbol.binding == 2 && symbol.type != 6) return {nullptr, nullptr};
        throw ElfError("Unresolved ELF symbol: " + symbol.name);
    };
    size_t descriptors = 0;
    for (const auto& mapping : mappings_) {
        for (const auto& s : mapping->file.dynamic.symbols)
            if (s.section != 0 && (s.name == "__tls_get_addr" || resource_import(s.name) != 0 ||
                (native_activity && native_activity_import_name(s.name)))) throw ElfError("Guest cannot replace a reserved runtime import");
        for (const auto& r : mapping->file.dynamic.relocations) if (r.type == 1031) ++descriptors;
    }
    if (descriptors > 16384) throw ElfError("Too many TLS descriptors");
    tls_arguments_.reserve(descriptors); // Relocated descriptors keep stable pointers.
    auto tls_index = [&](const Mapping& owner, const Relocation& r) -> TlsIndex {
        const auto def = r.symbol == 0 ? Definition{&owner, nullptr} : resolve(owner, owner.file.dynamic.symbols[r.symbol]);
        if (!def.mapping || !def.mapping->file.elf.tls || (def.symbol && def.symbol->type != 6))
            throw ElfError("TLS relocation does not resolve to a TLS definition");
        const auto offset = (def.symbol ? def.symbol->value : 0) + r.addend;
        if (offset >= def.mapping->file.elf.tls->memory_size) throw ElfError("TLS relocation offset is outside its block");
        uint64_t module = 1;
        for (const auto& m : mappings_) { if (m.get() == def.mapping) return {module, offset}; ++module; }
        throw ElfError("TLS module is not loaded");
    };
    // Eagerly bind every library and every PLT slot before invoking guest code.
    for (const auto& mapping : mappings_) {
        for (const auto& r : mapping->file.dynamic.relocations) {
            uint64_t value = 0;
            const bool tls_module = r.type == 16 || r.type == 1028;
            const bool tls_offset = r.type == 17 || r.type == 1029;
            if (r.type == relative) {
                value = reinterpret_cast<uint64_t>(mapping->base) + r.addend;
                ++relocations;
            } else if (tls_module || tls_offset || r.type == 1031) {
                if (tls_module && r.addend != 0) throw ElfError("Nonzero TLS module addend is unsupported");
                const auto index = tls_index(*mapping, r);
                if (r.type == 1031) {
#if defined(ANDRODOS_ARM64)
                    tls_arguments_.push_back(index);
                    const uint64_t words[] = {reinterpret_cast<uint64_t>(&androdos_tlsdesc_resolver),
                        reinterpret_cast<uint64_t>(&tls_arguments_.back())};
                    std::memcpy(mapping->base + r.target, words, sizeof(words));
                    ++tls_relocations;
                    continue;
#else
                    throw ElfError("ARM64 TLS descriptor in an x64 image");
#endif
                }
                value = tls_module ? index.module : index.offset;
                ++tls_relocations;
            } else {
                const auto& s = mapping->file.dynamic.symbols[r.symbol];
                if (native_activity && s.section == 0 && (s.type == 0 || s.type == 2)) {
                    if (r.addend != 0) throw ElfError("NativeActivity host import relocation addend must be zero");
                    value = native_activity_import(s, mapping->file.dynamic.needed);
                    if (value == 0) throw ElfError("Unsupported NativeActivity import: " + s.name + " version=" + s.version + " provider=" + s.version_library);
                } else if (!native_activity && s.section == 0 && (s.type == 0 || s.type == 2) && resource_import(s.name) != 0) {
                    value = resource_import(s.name);
                    if (s.name == "androdos_art_palette") uses_palette = true;
                    if (s.name == "androdos_art_memmap_test") uses_art_memmap = true;
                    if (s.name == "androdos_art_dex_test") uses_art_dex = true;
                } else if (s.name == "__tls_get_addr" && s.section == 0 && (s.type == 0 || s.type == 2)) {
#if defined(ANDRODOS_ARM64)
                    value = reinterpret_cast<uint64_t>(&host_tls_get_addr);
#else
                    value = reinterpret_cast<uint64_t>(&guest_tls_get_addr);
#endif
                } else {
                    const auto def = resolve(*mapping, s);
                    if (def.symbol && def.symbol->type == 6) throw ElfError("Ordinary relocation resolved to TLS storage");
                    value = def.mapping ? def.mapping->address(*def.symbol) : 0;
                }
                // x86-64 GLOB_DAT / JUMP_SLOT use S; ABS64 and AArch64 use S+A.
                if (machine == 183 || r.type == 1) value += r.addend;
                ++symbol_relocations;
            }
            std::memcpy(mapping->base + r.target, &value, sizeof(value));
        }
    }
    const auto& root = *mappings_[0];
    const auto found = root.file.dynamic.exports.find(native_activity ? "ANativeActivity_onCreate" : "androdos_guest_entry");
    if (found == root.file.dynamic.exports.end()) throw ElfError("ELF does not export the required entry point");
    const auto& symbol = root.file.dynamic.symbols[found->second];
    if (symbol.type != 2) throw ElfError("Invalid probe entry symbol");
    entry = root.base + symbol.value;
    auto optional_probe = [&](const char* name) -> void* {
        const auto item = root.file.dynamic.exports.find(name);
        if (item == root.file.dynamic.exports.end()) return nullptr;
        const auto& s = root.file.dynamic.symbols[item->second];
        if (s.type != 2) throw ElfError("Invalid TLS probe entry");
        return root.base + s.value;
    };
    tls_probe = optional_probe("androdos_tls_probe");
    tls_snapshot = optional_probe("androdos_tls_snapshot");
    resource_probe = optional_probe("androdos_resource_probe");
    aosp_probe = optional_probe("androdos_aosp_probe");
    sync_probe = optional_probe("androdos_sync_probe");
    thread_probe = optional_probe("androdos_thread_probe");
    // One explicit port hook, validated before any initializer or guest code.
    for (const auto& mapping : mappings_) {
        const auto item = mapping->file.dynamic.exports.find("androdos_thread_fini");
        if (item == mapping->file.dynamic.exports.end()) continue;
        const auto& hook_symbol = mapping->file.dynamic.symbols[item->second];
        if (thread_fini_ || hook_symbol.type != 2 || !mapping->file.elf.covers(hook_symbol.value, 1, 1))
            throw ElfError("Invalid or duplicate thread finalizer");
        thread_fini_ = mapping->base + hook_symbol.value;
    }
    std::vector<TlsTemplate> templates;
    for (const auto& mapping : mappings_) {
        TlsTemplate t;
        if (mapping->file.elf.tls) {
            const auto& segment = *mapping->file.elf.tls;
            t.size = segment.memory_size; t.alignment = segment.alignment;
            // Copy after relocations: initialized TLS pointers may be relocated.
            if (segment.file_size != 0)
                t.initial.assign(mapping->base + segment.address, mapping->base + segment.address + segment.file_size);
        }
        templates.push_back(std::move(t));
    }
    tls_domain_ = std::make_unique<TlsDomain>(std::move(templates));
    // Validate the ENTIRE initializer schedule before allowing any initializer
    // to execute. An invalid later module cannot trigger an earlier callback.
    auto& schedule = initialization_schedule_;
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
    if (tls_domain_->modules() != 0) main_binding_ = std::make_unique<TlsBinding>(*tls_domain_);
}
void Image::initialize() {
    if (initialized_) throw ElfError("ELF initializers already run");
    initialized_ = true;
    for (auto* initializer : initialization_schedule_) { invoke_initializer(initializer); ++initializers; }
    initialization_schedule_.clear();
}
void Image::finalize_thread() {
    if (initialized_ && thread_fini_) invoke_initializer(thread_fini_);
}
bool Image::executable(uint64_t address) const {
    for (const auto& mapping : mappings_) {
        const auto base = reinterpret_cast<uint64_t>(mapping->base);
        if (address >= base && mapping->file.elf.covers(address - base, 1, 1)) return true;
    }
    return false;
}
bool Image::writable(uint64_t address, uint64_t size) const {
    for (const auto& mapping : mappings_) {
        const auto base = reinterpret_cast<uint64_t>(mapping->base);
        if (address < base || !mapping->file.elf.covers(address - base, size, 2)) continue;
        const auto relative = address - base;
        for (const auto& s : mapping->file.elf.segments) {
            if (s.type != 0x6474e552 || s.memory_size == 0) continue;
            const auto start = s.address & ~uint64_t(4095), end = s.address + s.memory_size;
            if (relative < end && relative + size > start) return false;
        }
        return true;
    }
    return false;
}
Image::~Image() = default;
}
