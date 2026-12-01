#include "dynamic.hpp"
#include <iostream>
#include <functional>

using namespace androdos;
namespace {
void put(std::vector<uint8_t>& bytes, uint64_t offset, uint64_t value, unsigned width) {
    ElfFile::range(offset, width, bytes.size());
    for (unsigned i = 0; i < width; ++i) bytes[static_cast<size_t>(offset + i)] = static_cast<uint8_t>(value >> (8 * i));
}
uint64_t offset(const std::vector<uint8_t>& bytes, uint64_t address) {
    const ElfFile elf(bytes);
    for (const auto& s : elf.segments)
        if (s.type == 1 && address >= s.address && address - s.address < s.file_size) return s.offset + address - s.address;
    throw std::runtime_error("Test address is not file-backed");
}
uint64_t tag(const std::vector<uint8_t>& bytes, uint64_t key) {
    const ElfFile elf(bytes);
    for (const auto& s : elf.segments) if (s.type == 2)
        for (uint64_t o = 0; o < s.file_size; o += 16) {
            const auto at = s.offset + o, kind = ElfFile::u64(bytes, at);
            if (kind == key) return at;
            if (kind == 0) break;
        }
    throw std::runtime_error("Test fixture lacks required dynamic tag");
}
}
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    unsigned checks = 0;
    auto require = [&](bool good) { if (!good) throw std::runtime_error("Dynamic parser assertion failed at check " + std::to_string(checks + 1)); ++checks; };
    auto reject = [&](std::vector<uint8_t> bytes) {
        try { const ElfFile elf(bytes); const DynamicInfo dynamic(bytes, elf); }
        catch (const ElfError&) { ++checks; return; }
        throw std::runtime_error("Malformed dynamic metadata was accepted");
    };
    try {
        // A small source string table must not expand into unbounded copied
        // symbol names when thousands of symbols reuse the same long string.
        std::vector<uint8_t> bomb(65536);
        put(bomb, 0, 0x464c457f, 4); bomb[4] = 2; bomb[5] = 1; bomb[6] = 1;
        put(bomb, 16, 3, 2); put(bomb, 18, 62, 2); put(bomb, 20, 1, 4);
        put(bomb, 32, 64, 8); put(bomb, 52, 64, 2); put(bomb, 54, 56, 2); put(bomb, 56, 2, 2);
        put(bomb, 64, 1, 4); put(bomb, 68, 5, 4); put(bomb, 96, bomb.size(), 8);
        put(bomb, 104, bomb.size(), 8); put(bomb, 112, 4096, 8);
        put(bomb, 120, 2, 4); put(bomb, 124, 4, 4); put(bomb, 128, 256, 8); put(bomb, 136, 256, 8);
        put(bomb, 152, 96, 8); put(bomb, 160, 96, 8); put(bomb, 168, 8, 8);
        const uint64_t keys[] = {4, 5, 10, 6, 11, 0}, values[] = {0x300, 0xf000, 1026, 0x3000, 24, 0};
        for (unsigned i = 0; i < 6; ++i) { put(bomb, 256 + i * 16, keys[i], 8); put(bomb, 264 + i * 16, values[i], 8); }
        put(bomb, 0x300, 1, 4); put(bomb, 0x304, 2048, 4);
        for (size_t i = 1; i <= 1024; ++i) bomb[0xf000 + i] = 'a';
        for (uint64_t i = 1; i < 2048; ++i) { put(bomb, 0x3000 + i * 24, 1, 4); put(bomb, 0x3006 + i * 24, 1, 2); }
        bool budget_rejected = false;
        try { const ElfFile elf(bomb); const DynamicInfo d(bomb, elf); }
        catch (const ElfError& e) { budget_rejected = std::string(e.what()).find("metadata budget") != std::string::npos; }
        require(budget_rejected);
        const std::filesystem::path fixtures(argv[1]);
        for (const auto* arch : {"x64", "arm64"}) {
            const auto simple = read_elf((fixtures / (std::string("probe-") + arch + ".so")).wstring());
            const ElfFile simple_elf(simple); const DynamicInfo simple_dynamic(simple, simple_elf);
            require(simple_dynamic.needed.empty() && simple_dynamic.relocations.size() == 1);
            const auto linked = read_elf((fixtures / arch / "probe-linked.so").wstring());
            const ElfFile elf(linked); const DynamicInfo d(linked, elf);
            require(d.needed == std::vector<std::string>{"libandrodos_math.so"});
            require(d.init_array_size == 8 && d.exports.contains("androdos_guest_entry"));
            bool weak = false, absolute = false, plt = false, got = false;
            for (const auto& symbol : d.symbols) if (symbol.name == "androdos_missing_weak")
                weak = symbol.binding == 2 && symbol.section == 0;
            for (const auto& r : d.relocations) {
                absolute |= r.type == (elf.machine == 62 ? 1u : 257u) && r.addend == 8;
                plt |= r.type == (elf.machine == 62 ? 7u : 1026u);
                got |= r.type == (elf.machine == 62 ? 6u : 1025u);
            }
            require(weak && absolute && plt && got);
            const auto graph = ModuleSet::read(fixtures / arch / "probe-linked.so");
            require(graph.files.size() == 3 && graph.initialization_order == std::vector<size_t>{2, 1, 0});
            require(graph.files[2]->dynamic.init != 0 && graph.files[2]->dynamic.init_array_size == 8);
            auto bad = linked;
            put(bad, tag(bad, 30), 22, 8); reject(bad); // DT_TEXTREL
            bad = linked; put(bad, tag(bad, 1) + 8, UINT64_MAX, 8); reject(bad);
            bad = linked; put(bad, tag(bad, 27) + 8, 7, 8); reject(bad);
            bad = linked; put(bad, tag(bad, 25) + 8, ElfFile::max_image, 8); reject(bad);
            bad = linked;
            const auto hash = offset(bad, ElfFile::u64(bad, tag(bad, 4) + 8));
            put(bad, hash + 4, UINT32_MAX, 4); reject(bad);
            bad = linked; put(bad, hash + 8, UINT32_MAX, 4); reject(bad);
            bad = linked;
            const auto symbols = offset(bad, ElfFile::u64(bad, tag(bad, 6) + 8));
            put(bad, symbols + 24 + 4, 0x1a, 1); reject(bad); // IFUNC
            bad = linked; put(bad, tag(bad, 30), 4, 8); reject(bad); // duplicate tag
            uint32_t seed = elf.machine;
            for (unsigned trial = 0; trial < 5000; ++trial) {
                bad = linked;
                seed = seed * 1664525u + 1013904223u;
                const size_t at = seed % bad.size();
                bad[at] ^= static_cast<uint8_t>((seed >> 24) | 1);
                try { const ElfFile altered(bad); const DynamicInfo parsed(bad, altered);
                    require(parsed.symbols.size() <= 65536 && parsed.relocations.size() <= 65536);
                } catch (const ElfError&) { ++checks; }
            }
        }
        for (const auto* arch : {"x64", "arm64"}) {
            const auto bytes = read_elf((fixtures / arch / "probe-tls.so").wstring());
            const ElfFile elf(bytes); const DynamicInfo d(bytes, elf);
            require(elf.tls && elf.tls->alignment == 64 && elf.tls->memory_size > elf.tls->file_size);
            const auto graph = ModuleSet::read(fixtures / arch / "probe-tls.so");
            require(graph.files.size() == 2 && graph.files[1]->elf.tls.has_value());
            bool native_tls = false;
            for (const auto& r : d.relocations) native_tls |= r.type == (elf.machine == 62 ? 16u : 1031u);
            require(native_tls);
            const auto ph = ElfFile::u64(bytes, 32);
            uint64_t tls_header = 0;
            for (unsigned i = 0; i < ElfFile::u16(bytes, 56); ++i)
                if (ElfFile::u32(bytes, ph + i * 56) == 7) tls_header = ph + i * 56;
            require(tls_header != 0);
            auto bad = bytes; put(bad, tls_header + 48, 3, 8); reject(bad);
            bad = bytes; put(bad, tls_header + 40, 262145, 8); reject(bad);
            bad = bytes; put(bad, tls_header + 32, ElfFile::u64(bytes, tls_header + 40) + 1, 8); reject(bad);
            uint32_t seed = elf.machine + 35;
            for (unsigned trial = 0; trial < 2000; ++trial) {
                bad = bytes; seed = seed * 1664525u + 1013904223u;
                bad[seed % bad.size()] ^= static_cast<uint8_t>((seed >> 24) | 1);
                try { const ElfFile altered(bad); const DynamicInfo parsed(bad, altered); ++checks; }
                catch (const ElfError&) { ++checks; }
            }
        }
        for (const auto* name : {"../escape.so", "C:escape.so", "a/b.so", "a\\b.so", "NUL.so", "COM1.so", ".hidden.so", "a..b.so", "a.so.", "a.dll", ""})
            require(!DynamicInfo::safe_library_name(name));
        require(DynamicInfo::safe_library_name("libandrodos_math.so"));
        std::cout << "Dynamic linker metadata checks passed: " << checks << "\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << "\n"; return 1; }
}
