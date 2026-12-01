#include "elf.hpp"
#include <functional>
#include <iostream>

using namespace androdos;
void put(std::vector<uint8_t>& d, size_t o, uint64_t v, unsigned n) {
    for (unsigned i = 0; i < n; ++i) d.at(o + i) = static_cast<uint8_t>(v >> (i * 8));
}
std::vector<uint8_t> image() {
    std::vector<uint8_t> d(4096);
    put(d, 0, 0x464c457f, 4); d[4] = 2; d[5] = 1; d[6] = 1;
    put(d, 16, 3, 2); put(d, 18, 62, 2); put(d, 20, 1, 4);
    put(d, 32, 64, 8); put(d, 52, 64, 2); put(d, 54, 56, 2); put(d, 56, 1, 2);
    put(d, 64, 1, 4); put(d, 68, 5, 4); put(d, 96, 4096, 8); put(d, 104, 4096, 8); put(d, 112, 4096, 8);
    return d;
}
int main() {
    unsigned checks = 0;
    auto reject = [&](std::vector<uint8_t> d) {
        try { ElfFile f(d); (void)f; }
        catch (const ElfError&) { ++checks; return; }
        throw std::runtime_error("Malformed ELF was accepted");
    };
    try {
        auto good = image(); ElfFile valid(good);
        if (!valid.covers(0, 4096, 1) || valid.covers(4095, 2, 1)) throw std::runtime_error("Segment bounds failed");
        ++checks;
        for (size_t size = 0; size < 120; ++size) reject(std::vector<uint8_t>(good.begin(), good.begin() + size));
        auto bad = good; bad[4] = 1; reject(bad);
        bad = good; bad[5] = 2; reject(bad);
        bad = good; put(bad, 18, 3, 2); reject(bad);
        bad = good; put(bad, 16, 2, 2); reject(bad);
        bad = good; put(bad, 32, UINT64_MAX, 8); reject(bad);
        bad = good; put(bad, 56, 129, 2); reject(bad);
        bad = good; put(bad, 68, 7, 4); reject(bad);
        bad = good; put(bad, 80, UINT64_MAX, 8); reject(bad);
        bad = good; put(bad, 104, 1024, 8); reject(bad);
        bad = good; put(bad, 112, 3, 8); reject(bad);
        bad = good; put(bad, 64, 3, 4); reject(bad);
        bad = good; put(bad, 64, 7, 4); reject(bad);
        bad = good; put(bad, 68, 4, 4); reject(bad);
        // Deterministic damaged-input sweep: successful parses are allowed,
        // but all accepted images must keep their bounds and size limits.
        uint32_t seed = 0x4144524f;
        for (unsigned trial = 0; trial < 2000; ++trial) {
            bad = good;
            seed = seed * 1664525u + 1013904223u;
            const size_t at = seed % 120;
            bad[at] ^= static_cast<uint8_t>((seed >> 24) | 1);
            try { ElfFile f(bad); if (f.image_size > ElfFile::max_image) return 1; }
            catch (const ElfError&) { }
            ++checks;
        }
        std::cout << "ELF parser checks passed: " << checks << "\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << "\n"; return 1; }
}
