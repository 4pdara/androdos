#include "dynamic.hpp"
#include <algorithm>
#include <iostream>

using namespace androdos;
namespace {
void put(std::vector<uint8_t>& bytes, uint64_t offset, uint64_t value, unsigned width = 8) {
    ElfFile::range(offset, width, bytes.size());
    for (unsigned i = 0; i < width; ++i) bytes[static_cast<size_t>(offset + i)] = static_cast<uint8_t>(value >> (i * 8));
}
// Independent ELF64 input: RX metadata, RW data/BSS, no section headers.
// The RELR words below are hand-encoded from gABI 6.2, not by the decoder.
std::vector<uint8_t> fixture(const std::vector<uint64_t>& words, uint16_t machine,
                             uint64_t file_size = 0x3000, uint64_t memory_size = 0x5000) {
    std::vector<uint8_t> bytes(static_cast<size_t>(0x1000 + file_size));
    put(bytes, 0, 0x464c457f, 4); bytes[4] = 2; bytes[5] = 1; bytes[6] = 1;
    put(bytes, 16, 3, 2); put(bytes, 18, machine, 2); put(bytes, 20, 1, 4);
    put(bytes, 32, 64); put(bytes, 52, 64, 2); put(bytes, 54, 56, 2); put(bytes, 56, 3, 2);
    auto segment = [&](uint64_t at, uint32_t type, uint32_t flags, uint64_t address, uint64_t size, uint64_t memory) {
        put(bytes, at, type, 4); put(bytes, at + 4, flags, 4);
        put(bytes, at + 8, address); put(bytes, at + 16, address);
        put(bytes, at + 32, size); put(bytes, at + 40, memory); put(bytes, at + 48, 8);
    };
    segment(64, 1, 5, 0, 0x1000, 0x1000);
    segment(120, 1, 6, 0x1000, file_size, memory_size);
    segment(176, 2, 4, 0x200, 0x180, 0x180);
    const uint64_t keys[] = {4, 5, 10, 6, 11, 35, 36, 37, 7, 8, 9, 0};
    const uint64_t values[] = {0x400, 0x480, 1, 0x500, 24, words.size() * 8, 0x2000, 8, 0x800, 0, 24, 0};
    for (size_t i = 0; i < std::size(keys); ++i) { put(bytes, 0x200 + i * 16, keys[i]); put(bytes, 0x208 + i * 16, values[i]); }
    put(bytes, 0x400, 1, 4); put(bytes, 0x404, 1, 4); // one bucket and null symbol
    for (size_t i = 0; i < words.size(); ++i) put(bytes, 0x2000 + i * 8, words[i]);
    return bytes;
}
void tag(std::vector<uint8_t>& bytes, uint64_t key, uint64_t value) {
    for (uint64_t at = 0x200; at < 0x380; at += 16) {
        if (ElfFile::u64(bytes, at) == key) { put(bytes, at + 8, value); return; }
    }
    throw std::runtime_error("Test dynamic tag missing");
}
}
int main(int argc, char** argv) {
    unsigned checks = 0;
    auto require = [&](bool good) { if (!good) throw std::runtime_error("RELR assertion " + std::to_string(checks + 1)); ++checks; };
    auto reject = [&](const std::vector<uint8_t>& bytes, const char* reason) {
        try { const ElfFile elf(bytes); const DynamicInfo dynamic(bytes, elf); }
        catch (const ElfError& e) { require(std::string(e.what()).find(reason) != std::string::npos); return; }
        throw std::runtime_error(std::string("Accepted malformed RELR: ") + reason);
    };
    try {
        for (const uint16_t machine : {uint16_t(62), uint16_t(183)}) {
            auto bytes = fixture({0x1000, 0x800000000000000b, 3, 0x1800}, machine);
            const uint64_t targets[] = {0x1000, 0x1008, 0x1018, 0x11f8, 0x1200, 0x1800};
            for (size_t i = 0; i < std::size(targets); ++i) put(bytes, targets[i], 0x180 + i * 8);
            const ElfFile elf(bytes); const DynamicInfo dynamic(bytes, elf);
            require(dynamic.relocations.size() == std::size(targets));
            for (size_t i = 0; i < std::size(targets); ++i) {
                const auto& r = dynamic.relocations[i];
                require(r.target == targets[i] && r.addend == 0x180 + i * 8 && r.symbol == 0 && r.type == (machine == 62 ? 8u : 1027u));
            }
            auto accepted = fixture({0x1002, 1, 3, 0x4010, 0x3ffe}, machine);
            put(accepted, 0x1002, 0x180); put(accepted, 0x3ffe, 0x180, 2);
            const ElfFile partial(accepted); const DynamicInfo zero_fill(accepted, partial);
            require(zero_fill.relocations.size() == 4 && zero_fill.relocations[1].target == 0x1202);
            require(zero_fill.relocations[2].addend == 0 && zero_fill.relocations[3].addend == 0x180);
            const auto empty = fixture({}, machine); const ElfFile empty_elf(empty);
            require(DynamicInfo(empty, empty_elf).relocations.empty());
            // RELR precedes the main RELA table, even though it is decoded last.
            auto mixed = bytes;
            tag(mixed, 8, 24); put(mixed, 0x800, 0x1900); put(mixed, 0x808, machine == 62 ? 8 : 1027); put(mixed, 0x810, 0x180);
            const ElfFile mixed_elf(mixed); const DynamicInfo both(mixed, mixed_elf);
            require(both.relocations.size() == 7 && both.relocations.front().target == 0x1000 && both.relocations.back().target == 0x1900);
            // A native-only caller uses the same bounded relocation decoder.
            require(DynamicInfo(mixed, mixed_elf, true).relocations.size() == 7);
            auto bad = mixed; put(bad, 0x800, 0x1000); reject(bad, "Overlapping");
            bad = mixed; put(bad, 0x800, 0x1004); reject(bad, "Overlapping");
            bad = bytes; tag(bad, 37, 16); reject(bad, "RELR tags");
            bad = bytes; tag(bad, 35, 9); reject(bad, "RELR tags");
            bad = bytes; tag(bad, 35, 65537 * 8); reject(bad, "RELR tags");
            bad = bytes; tag(bad, 36, 0x2002); reject(bad, "RELR tags");
            bad = bytes; tag(bad, 36, 0x5000); reject(bad, "file-backed");
            bad = bytes; tag(bad, 36, UINT64_MAX - 7); reject(bad, "readable segments");
            for (const uint64_t missing : {35u, 36u, 37u}) {
                bad = bytes;
                for (uint64_t at = 0x200; at < 0x380; at += 16)
                    if (ElfFile::u64(bad, at) == missing) { put(bad, at, 21); put(bad, at + 8, 0); break; }
                reject(bad, "RELR tags");
            }
            reject(fixture({3}, machine), "bitmap cursor");
            reject(fixture({1}, machine), "bitmap cursor");
            reject(fixture({0x600}, machine), "permitted segment");
            reject(fixture({0x5ffc}, machine), "permitted segment");
            reject(fixture({UINT64_MAX - 1}, machine), "permitted segment");
            reject(fixture({0x1000, 0x1000}, machine), "Overlapping");
            reject(fixture({0x1000, 0x1002}, machine), "Overlapping");
            bad = fixture({0x1000}, machine); put(bad, 0x1000, UINT64_MAX); reject(bad, "implicit addend");
            bad = fixture({0x1000}, machine); put(bad, 0x1000, 0x6000); reject(bad, "implicit addend");
            bad = fixture({ElfFile::max_image - 8, 1}, machine, 0x3000, ElfFile::max_image - 0x1000);
            reject(bad, "bitmap cursor");
            std::vector<uint64_t> dense(1042, UINT64_MAX); dense[0] = 0x10000;
            reject(fixture(dense, machine, 0x5000, 0x90000), "relocation budget");
            // DT_RELACOUNT refers only to main RELA, never to PLT or RELR.
            bad = bytes; put(bad, 0x2b0, 0x6ffffff9); put(bad, 0x2b8, 1);
            reject(bad, "RELACOUNT");
            bad = mixed; put(bad, 0x2b0, 0x6ffffff9); put(bad, 0x2b8, 1);
            const ElfFile counted_elf(bad);
            require(DynamicInfo(bad, counted_elf).relocations.size() == 7);
            tag(bad, 8, 48);
            for (unsigned i = 0; i < 24; ++i) bad[0x800 + i] = 0; // NONE, then RELATIVE
            put(bad, 0x818, 0x1900); put(bad, 0x820, machine == 62 ? 8 : 1027); put(bad, 0x828, 0x180);
            reject(bad, "RELACOUNT order");
            uint32_t seed = machine;
            for (unsigned trial = 0; trial < 2000; ++trial) {
                bad = bytes; seed = seed * 1664525u + 1013904223u;
                const size_t at = 0x2000 + seed % 32;
                bad[at] ^= static_cast<uint8_t>((seed >> 24) | 1);
                try { const ElfFile changed(bad); const DynamicInfo parsed(bad, changed);
                    require(parsed.relocations.size() <= 65536);
                    for (const auto& r : parsed.relocations) require(changed.covers(r.target, 8, 2));
                } catch (const ElfError&) { ++checks; }
            }
        }
        if (argc == 2) {
            // Compiler-produced inputs complement the hand-encoded decoder cases.
            const std::filesystem::path fixtures(argv[1]);
            for (const auto* arch : {"x64", "arm64"}) {
                const auto bytes = read_elf((fixtures / (std::string("probe-relr-") + arch + ".so")).wstring());
                const ElfFile elf(bytes); const DynamicInfo dynamic(bytes, elf);
                require(dynamic.relocations.size() >= 130);
                require(std::count_if(dynamic.relocations.begin(), dynamic.relocations.end(), [&](const Relocation& r) {
                    return r.type == (elf.machine == 62 ? 8u : 1027u);
                }) >= 130);
                require(dynamic.exports.contains("androdos_guest_entry"));
            }
        }
        std::cout << "ELF RELR checks passed: " << checks << "\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << "\n"; return 1; }
}
