#include "dynamic.hpp"
#include <algorithm>
#include <functional>
#include <map>
#include <set>
#if defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace androdos {
namespace {
uint64_t file_offset(const ElfFile& elf, uint64_t address, uint64_t length) {
    if (!elf.covers(address, length, 4)) throw ElfError("Dynamic metadata is outside readable segments");
    for (const auto& s : elf.segments)
        if (s.type == 1 && address >= s.address && address - s.address <= s.file_size &&
            length <= s.file_size - (address - s.address)) return s.offset + address - s.address;
    throw ElfError("Dynamic metadata must be file-backed");
}
std::string lower_ascii(std::string name) {
    for (auto& c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    return name;
}
std::vector<uint8_t> read_regular(const std::filesystem::path& path) {
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path)))
        throw ElfError("Dependency must be a regular file, without symlinks");
#if defined(_WIN32)
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
        throw ElfError("Dependency reparse points are rejected");
#endif
    return read_elf(path.wstring());
}
}
bool DynamicInfo::safe_library_name(const std::string& name) {
    if (name.empty() || name.size() > 128 || name.front() == '.' || name.back() == '.' ||
        name.find("..") != std::string::npos || !name.ends_with(".so")) return false;
    for (const char c : name)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return false;
    // Keep device names and Windows filename aliases out of the namespace.
    const auto stem = lower_ascii(name.substr(0, name.find('.')));
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
        (stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) &&
         stem[3] >= '0' && stem[3] <= '9')) return false;
    return true;
}
DynamicInfo::DynamicInfo(std::span<const uint8_t> bytes, const ElfFile& elf, bool native_activity) {
    std::map<uint64_t, uint64_t> tags;
    std::vector<uint64_t> needed_offsets;
    bool dynamic_found = false;
    for (const auto& s : elf.segments) {
        if (s.type != 2) continue;
        dynamic_found = true;
        const auto start = file_offset(elf, s.address, s.file_size);
        if (start != s.offset || s.file_size / 16 > 4096) throw ElfError("Invalid dynamic table mapping");
        bool ended = false;
        for (uint64_t o = 0; o < s.file_size; o += 16) {
            const auto tag = ElfFile::u64(bytes, start + o), value = ElfFile::u64(bytes, start + o + 8);
            if (tag == 0) { ended = true; break; }
            if (tag == 1) { needed_offsets.push_back(value); continue; }
            // This milestone deliberately implements a small ABI subset. Never
            // silently skip search paths, unsupported versions, APS2 or fini.
            switch (tag) {
            case 2: case 3: case 4: case 5: case 6: case 7: case 8: case 9:
            case 10: case 11: case 12: case 14: case 20: case 21: case 23:
            case 24: case 25: case 27: case 30: case 35: case 36: case 37: case 0x6ffffef5:
            case 0x6ffffff9: case 0x6ffffffb: break;
            case 0x6ffffff0: case 0x6ffffffe: case 0x6fffffff:
                if (!native_activity) throw ElfError("Versioned ELF is outside the probe ABI");
                break;
            default: throw ElfError("Unsupported ELF dynamic tag: " + std::to_string(tag));
            }
            if (!tags.emplace(tag, value).second) throw ElfError("Duplicate ELF dynamic tag");
        }
        if (!ended) throw ElfError("Unterminated ELF dynamic table");
    }
    if (!dynamic_found) throw ElfError("ELF needs a dynamic table");
    auto get = [&](uint64_t tag) { const auto it = tags.find(tag); return it == tags.end() ? uint64_t(0) : it->second; };
    if ((get(30) & ~uint64_t(8)) != 0 || (get(0x6ffffffb) & ~uint64_t(1)) != 0 || get(21) != 0)
        throw ElfError("Unsupported ELF dynamic flags");
    const auto strings_size = get(10);
    if (!tags.contains(4) || !tags.contains(5) || !tags.contains(6) || get(11) != 24 ||
        strings_size == 0 || strings_size > 1024 * 1024) throw ElfError("Invalid dynamic symbol metadata");
    const auto strings = file_offset(elf, get(5), strings_size);
    if (bytes[static_cast<size_t>(strings)] != 0) throw ElfError("Invalid string table zero entry");
    auto string = [&](uint64_t index) {
        if (index >= strings_size) throw ElfError("Invalid dynamic string offset");
        std::string result;
        while (index < strings_size && result.size() <= 1024) {
            const auto c = bytes[static_cast<size_t>(strings + index++)];
            if (c == 0) return result;
            result += static_cast<char>(c);
        }
        throw ElfError("Unterminated or oversized dynamic string");
    };
    if (needed_offsets.size() > 31) throw ElfError("Too many ELF dependencies");
    std::set<std::string> names;
    for (const auto index : needed_offsets) {
        const auto name = string(index);
        if (!safe_library_name(name)) throw ElfError("Unsafe ELF dependency name");
        if (!names.insert(lower_ascii(name)).second) throw ElfError("Duplicate ELF dependency name");
        needed.push_back(name);
    }
    if (tags.contains(14)) {
        soname = string(get(14));
        if (!safe_library_name(soname)) throw ElfError("Unsafe ELF SONAME");
    }
    const auto hash = file_offset(elf, get(4), 8);
    const auto buckets = ElfFile::u32(bytes, hash), count = ElfFile::u32(bytes, hash + 4);
    if (buckets == 0 || buckets > 65536 || count == 0 || count > 65536) throw ElfError("Invalid ELF hash counts");
    const auto hash_size = uint64_t(8) + uint64_t(buckets + count) * 4;
    file_offset(elf, get(4), hash_size);
    for (uint64_t o = 8; o < hash_size; o += 4)
        if (ElfFile::u32(bytes, hash + o) >= count) throw ElfError("Invalid ELF hash symbol index");
    const auto symbol_table = file_offset(elf, get(6), uint64_t(count) * 24);
    struct Version { std::string library, name; };
    std::map<uint16_t, Version> versions;
    uint64_t versym = 0;
    if (tags.contains(0x6ffffff0) || tags.contains(0x6ffffffe) || tags.contains(0x6fffffff)) {
        if (!native_activity || !tags.contains(0x6ffffff0) || !tags.contains(0x6ffffffe) ||
            !tags.contains(0x6fffffff) || get(0x6fffffff) == 0 || get(0x6fffffff) > 8)
            throw ElfError("Incomplete native ELF version requirements");
        versym = file_offset(elf, get(0x6ffffff0), uint64_t(count) * 2);
        uint64_t cursor = get(0x6ffffffe);
        for (uint64_t v = 0; v < get(0x6fffffff); ++v) {
            const auto offset = file_offset(elf, cursor, 16);
            const auto n = ElfFile::u16(bytes, offset + 2);
            const auto library = string(ElfFile::u32(bytes, offset + 4));
            const auto aux_offset = ElfFile::u32(bytes, offset + 8), next = ElfFile::u32(bytes, offset + 12);
            if (ElfFile::u16(bytes, offset) != 1 || n == 0 || n > 8 || aux_offset < 16 ||
                (aux_offset & 3) != 0 || (library != "libandroid.so" && library != "liblog.so") ||
                std::find(needed.begin(), needed.end(), library) == needed.end())
                throw ElfError("Unsupported native ELF version provider");
            uint64_t aux = cursor + aux_offset;
            if (aux < cursor) throw ElfError("Version auxiliary offset overflow");
            for (uint16_t k = 0; k < n; ++k) {
                const auto a = file_offset(elf, aux, 16);
                const auto id = ElfFile::u16(bytes, a + 6);
                const auto name = string(ElfFile::u32(bytes, a + 8));
                const auto next_aux = ElfFile::u32(bytes, a + 12);
                uint32_t hash_value = 0;
                for (const unsigned char c : name) {
                    hash_value = (hash_value << 4) + c;
                    const auto high = hash_value & 0xf0000000u;
                    if (high != 0) hash_value ^= high >> 24;
                    hash_value &= ~high;
                }
                const auto expected_version = library == "libandroid.so" ? "LIBANDROID" : "LIBLOG";
                if (id < 2 || id > 64 || name != expected_version || ElfFile::u16(bytes, a + 4) != 0 ||
                    ElfFile::u32(bytes, a) != hash_value || !versions.emplace(id, Version{library, name}).second)
                    throw ElfError("Invalid or unsupported native symbol version");
                if ((k + 1 == n && next_aux != 0) || (k + 1 < n && (next_aux < 16 || (next_aux & 3) != 0)))
                    throw ElfError("Invalid version auxiliary chain");
                if (aux + next_aux < aux) throw ElfError("Version auxiliary chain overflow");
                aux += next_aux;
            }
            if ((v + 1 == get(0x6fffffff) && next != 0) ||
                (v + 1 < get(0x6fffffff) && (next < 16 || (next & 3) != 0)))
                throw ElfError("Invalid version requirement chain");
            if (cursor + next < cursor) throw ElfError("Version chain overflow");
            cursor += next;
        }
    }
    for (uint64_t i = 0; i < count; ++i) {
        const auto o = symbol_table + i * 24;
        const auto info = bytes[static_cast<size_t>(o + 4)], other = bytes[static_cast<size_t>(o + 5)];
        Symbol s{string(ElfFile::u32(bytes, o)), static_cast<uint8_t>(info >> 4), static_cast<uint8_t>(info & 15),
            static_cast<uint8_t>(other & 3), ElfFile::u16(bytes, o + 6), ElfFile::u64(bytes, o + 8), ElfFile::u64(bytes, o + 16), {}, {}};
        if (versym != 0) {
            const auto id = ElfFile::u16(bytes, versym + i * 2);
            if (id > 1) {
                const auto version = versions.find(id);
                if (version == versions.end() || s.section != 0) throw ElfError("Unsupported symbol version index");
                s.version = version->second.name; s.version_library = version->second.library;
            } else if ((i == 0 && id != 0) || (i != 0 && s.binding != 0 && id == 0)) {
                throw ElfError("Invalid local/global symbol version");
            }
        }
        symbol_name_bytes += s.name.size();
        if (symbol_name_bytes > 1024 * 1024) throw ElfError("ELF symbol names exceed metadata budget");
        if (s.binding > 2 || (s.type > 2 && s.type != 6) || (other & ~3) != 0 || s.section >= 0xff00)
            throw ElfError("Unsupported ELF symbol type, binding or section");
        if (i == 0 && (!s.name.empty() || info != 0 || other != 0 || s.section != 0 || s.value != 0 || s.size != 0))
            throw ElfError("Invalid ELF symbol zero entry");
        if (s.type == 6 && s.section != 0 && (!elf.tls || s.value >= elf.tls->memory_size ||
            s.size > elf.tls->memory_size - s.value)) throw ElfError("ELF TLS symbol is outside its block");
        if (s.section != 0 && s.type != 6 && !elf.covers(s.value, s.size == 0 ? 1 : s.size, s.type == 2 ? 1u : 4u))
            throw ElfError("Defined ELF symbol is outside its segment");
        if (s.section == 0 && (s.value != 0 || (i != 0 && (s.binding == 0 || s.visibility != 0 || s.name.empty()))))
            throw ElfError("Invalid undefined ELF symbol");
        if (s.section != 0 && s.binding != 0 && (s.visibility == 0 || s.visibility == 3) && !s.name.empty())
            if (!exports.emplace(s.name, static_cast<size_t>(i)).second) throw ElfError("Duplicate exported ELF symbol");
        symbols.push_back(std::move(s));
    }
    std::map<uint64_t, uint64_t> targets;
    auto reserve_target = [&](uint64_t target, uint64_t width) {
        if (!elf.covers(target, width, 2)) throw ElfError("ELF relocation is outside a permitted segment");
        // RELA, PLT and expanded RELR share one write set. This must also
        // reject partial overlaps, before any image can execute code.
        auto next = targets.lower_bound(target);
        if ((next != targets.end() && next->first - target < width) ||
            (next != targets.begin() && target < std::prev(next)->second))
            throw ElfError("Overlapping ELF relocation targets");
        targets.emplace(target, target + width);
    };
    auto read_rela = [&](uint64_t address, uint64_t size) {
        if (size == 0) return;
        if (size % 24 != 0 || size / 24 > 65536 - relocations.size()) throw ElfError("Invalid ELF RELA size");
        const auto table = file_offset(elf, address, size);
        for (uint64_t o = 0; o < size; o += 24) {
            const auto target = ElfFile::u64(bytes, table + o), info = ElfFile::u64(bytes, table + o + 8);
            const auto type = static_cast<uint32_t>(info), index = static_cast<uint32_t>(info >> 32);
            const auto addend = ElfFile::u64(bytes, table + o + 16);
            if (type == 0) { if (index != 0) throw ElfError("Invalid NONE relocation"); continue; }
            const bool relative = type == (elf.machine == 62 ? 8u : 1027u);
            const bool symbolic = elf.machine == 62 ? (type == 1 || type == 6 || type == 7) :
                (type == 257 || type == 1025 || type == 1026);
            const bool tls = elf.machine == 62 ? (type == 16 || type == 17) :
                (type == 1028 || type == 1029 || type == 1031);
            if (!relative && !symbolic && !tls) throw ElfError("Unsupported ELF relocation type");
            const uint64_t width = type == 1031 ? 16 : 8;
            reserve_target(target, width);
            if ((relative && (index != 0 || !elf.covers(addend, 1, 4))) || (symbolic && (index == 0 || index >= count)) || (tls && index >= count))
                throw ElfError("Invalid ELF relocation symbol or addend");
            if (tls && ((index == 0 && !elf.tls) || (index != 0 && symbols[index].type != 6)))
                throw ElfError("TLS relocation requires a TLS symbol or local TLS block");
            if (symbolic && symbols[index].type == 6) throw ElfError("Ordinary relocation cannot bind a TLS symbol");
            relocations.push_back({target, addend, type, index});
        }
    };
    if (tags.contains(7) || tags.contains(8) || tags.contains(9)) {
        if (!tags.contains(7) || !tags.contains(8) || get(9) != 24) throw ElfError("Invalid ELF RELA tags");
        read_rela(get(7), get(8));
    }
    if (tags.contains(23) || tags.contains(2) || tags.contains(20)) {
        if (!tags.contains(23) || !tags.contains(2) || get(20) != 7) throw ElfError("Only RELA PLT relocations are supported");
        read_rela(get(23), get(2));
    }
    const auto relative_count = get(0x6ffffff9);
    if (relative_count > get(8) / 24) throw ElfError("Invalid ELF RELACOUNT");
    if (relative_count != 0) {
        const auto table = file_offset(elf, get(7), get(8));
        for (uint64_t i = 0; i < relative_count; ++i)
            // Count the original records, including NONE entries that are not
            // retained in the expanded write set; PLT/RELR cannot satisfy it.
            if (ElfFile::u64(bytes, table + i * 24 + 8) != (elf.machine == 62 ? 8u : 1027u))
                throw ElfError("Invalid ELF RELACOUNT order");
    }
    if (tags.contains(35) || tags.contains(36) || tags.contains(37)) {
        if (!tags.contains(35) || !tags.contains(36) || !tags.contains(37) || get(37) != 8 ||
            get(35) % 8 != 0 || get(35) / 8 > 65536 || get(36) % 8 != 0)
            throw ElfError("Invalid ELF RELR tags or size");
        const auto rela_count = relocations.size();
        const auto table = get(35) == 0 ? 0 : file_offset(elf, get(36), get(35));
        uint64_t cursor = 0;
        bool anchored = false;
        auto append_relative = [&](uint64_t target) {
            if (relocations.size() >= 65536) throw ElfError("Expanded ELF RELR exceeds relocation budget");
            reserve_target(target, 8);
            // Implicit addends come from the original loaded image, including
            // zero-filled bytes when the word straddles .data and .bss.
            uint64_t addend = 0;
            for (const auto& segment : elf.segments) {
                if (segment.type != 1 || target < segment.address || target - segment.address >= segment.memory_size) continue;
                const auto delta = target - segment.address;
                const auto available = delta < segment.file_size ? std::min(uint64_t(8), segment.file_size - delta) : 0;
                for (uint64_t i = 0; i < available; ++i)
                    addend |= uint64_t(bytes[static_cast<size_t>(segment.offset + delta + i)]) << (8 * i);
                break;
            }
            if (!elf.covers(addend, 1, 4)) throw ElfError("Invalid ELF RELR implicit addend");
            relocations.push_back({target, addend, elf.machine == 62 ? 8u : 1027u, 0});
        };
        for (uint64_t o = 0; o < get(35); o += 8) {
            const auto word = ElfFile::u64(bytes, table + o);
            if ((word & 1) == 0) {
                append_relative(word);
                cursor = word + 8; // append_relative already bounded this write.
                anchored = true;
            } else {
                if (!anchored || cursor > ElfFile::max_image || 63 * 8 > ElfFile::max_image - cursor)
                    throw ElfError("Invalid ELF RELR bitmap cursor");
                for (unsigned bit = 1; bit < 64; ++bit)
                    if ((word & (uint64_t(1) << bit)) != 0) append_relative(cursor + uint64_t(bit - 1) * 8);
                cursor += 63 * 8;
            }
        }
        // gABI requires RELR before RELA. Image consumes the same validated
        // relative-relocation representation and retains its W^X/RELRO gates.
        std::rotate(relocations.begin(), relocations.begin() + static_cast<std::ptrdiff_t>(rela_count), relocations.end());
    }
    init = get(12); init_array = get(25); init_array_size = get(27);
    if (init != 0 && !elf.covers(init, 1, 1)) throw ElfError("Initializer is outside executable segments");
    if (tags.contains(25) != tags.contains(27) || init_array_size % 8 != 0 || init_array_size > 8192 ||
        (init_array_size != 0 && !elf.covers(init_array, init_array_size, 4))) throw ElfError("Invalid ELF initializer array");
    unsigned relro_count = 0;
    for (const auto& s : elf.segments) if (s.type == 0x6474e552 && s.memory_size != 0) {
        if (++relro_count > 1 || !elf.covers(s.address, s.memory_size, 2) ||
            ((s.address + s.memory_size) & 4095) != 0) throw ElfError("Invalid ELF RELRO range");
    }
}
ModuleFile::ModuleFile(std::string module_name, std::vector<uint8_t> data, bool native_activity) :
    name(std::move(module_name)), bytes(std::move(data)), elf(bytes), dynamic(bytes, elf, native_activity) {}
ModuleSet ModuleSet::read(const std::filesystem::path& root, bool native_activity) {
    ModuleSet set;
    const auto directory = std::filesystem::absolute(root).parent_path();
    set.files.push_back(std::make_unique<ModuleFile>("androdos-root.so", read_regular(root), native_activity));
    std::map<std::string, size_t> indices{{"androdos-root.so", 0}};
    std::vector<std::vector<size_t>> edges(1);
    uint64_t file_bytes = set.files[0]->bytes.size(), image_bytes = set.files[0]->elf.image_size;
    uint64_t symbol_count = set.files[0]->dynamic.symbols.size();
    uint64_t relocation_count = set.files[0]->dynamic.relocations.size();
    uint64_t name_bytes = set.files[0]->dynamic.symbol_name_bytes;
    uint64_t tls_bytes = set.files[0]->elf.tls ? set.files[0]->elf.tls->memory_size : 0;
    for (size_t i = 0; i < set.files.size(); ++i) {
        // ModuleFile is heap-owned: growing the vector cannot invalidate it.
        const auto& parent = *set.files[i];
        for (const auto& name : parent.dynamic.needed) {
            if (native_activity) {
                if (name == "libandroid.so" || name == "liblog.so") continue;
                throw ElfError("Unsupported NativeActivity system dependency: " + name);
            }
            const auto key = lower_ascii(name);
            auto found = indices.find(key);
            size_t index = 0;
            if (found != indices.end()) {
                index = found->second;
                if (set.files[index]->name != name) throw ElfError("Case-colliding ELF dependency names");
            } else {
                if (set.files.size() >= 32) throw ElfError("ELF dependency graph exceeds 32 modules");
                auto file = std::make_unique<ModuleFile>(name, read_regular(directory / name));
                if (file->elf.machine != set.files[0]->elf.machine) throw ElfError("Dependency architecture mismatch");
                if (file->dynamic.soname != name) throw ElfError("Dependency SONAME mismatch");
                file_bytes += file->bytes.size(); image_bytes += file->elf.image_size;
                tls_bytes += file->elf.tls ? file->elf.tls->memory_size : 0;
                if (tls_bytes > 1024 * 1024) throw ElfError("ELF graph exceeds TLS memory budget");
                symbol_count += file->dynamic.symbols.size(); relocation_count += file->dynamic.relocations.size();
                name_bytes += file->dynamic.symbol_name_bytes;
                if (symbol_count > 131072 || relocation_count > 262144 || name_bytes > 4 * 1024 * 1024)
                    throw ElfError("ELF dependency graph exceeds metadata budget");
                if (file_bytes > 64 * 1024 * 1024 || image_bytes > 128 * 1024 * 1024)
                    throw ElfError("ELF dependency graph exceeds memory budget");
                index = set.files.size(); indices.emplace(key, index);
                set.files.push_back(std::move(file)); edges.emplace_back();
            }
            edges[i].push_back(index);
        }
    }
    std::vector<uint8_t> state(set.files.size());
    std::function<void(size_t)> visit = [&](size_t i) {
        if (state[i] == 1) throw ElfError("Cyclic ELF dependencies are not supported yet");
        if (state[i] == 2) return;
        state[i] = 1;
        for (const auto next : edges[i]) visit(next);
        state[i] = 2; set.initialization_order.push_back(i);
    };
    visit(0);
    return set;
}
}
