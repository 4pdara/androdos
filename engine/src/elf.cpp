#include "elf.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <limits>

namespace androdos {
void ElfFile::range(uint64_t offset, uint64_t length, uint64_t total) {
    if (offset > total || length > total - offset) throw ElfError("ELF range is out of bounds");
}
uint16_t ElfFile::u16(std::span<const uint8_t> d, uint64_t o) {
    range(o, 2, d.size());
    return static_cast<uint16_t>(d[static_cast<size_t>(o)] | (d[static_cast<size_t>(o + 1)] << 8));
}
uint32_t ElfFile::u32(std::span<const uint8_t> d, uint64_t o) {
    range(o, 4, d.size());
    uint32_t v = 0;
    for (unsigned i = 0; i < 4; ++i) v |= uint32_t(d[static_cast<size_t>(o + i)]) << (i * 8);
    return v;
}
uint64_t ElfFile::u64(std::span<const uint8_t> d, uint64_t o) {
    range(o, 8, d.size());
    uint64_t v = 0;
    for (unsigned i = 0; i < 8; ++i) v |= uint64_t(d[static_cast<size_t>(o + i)]) << (i * 8);
    return v;
}
ElfFile::ElfFile(std::span<const uint8_t> d) {
    if (d.size() < 64 || d.size() > max_file) throw ElfError("ELF file size is unsupported");
    if (u32(d, 0) != 0x464c457f || d[4] != 2 || d[5] != 1 || d[6] != 1)
        throw ElfError("Expected little-endian ELF64 version 1");
    if (u16(d, 16) != 3 || u32(d, 20) != 1) throw ElfError("Only ET_DYN images are supported");
    machine = u16(d, 18);
    if (machine != 62 && machine != 183) throw ElfError("Unsupported ELF machine");
    if (u16(d, 52) != 64 || u16(d, 54) != 56) throw ElfError("Unsupported ELF header layout");
    const auto count = u16(d, 56);
    if (count == 0 || count > 128) throw ElfError("Unsupported program header count");
    const auto table = u64(d, 32);
    range(table, uint64_t(count) * 56, d.size());
    entry = u64(d, 24);
    bool load = false, executable = false;
    unsigned dynamics = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto p = table + uint64_t(i) * 56;
        Segment s{u32(d, p), u32(d, p + 4), u64(d, p + 8), u64(d, p + 16),
            u64(d, p + 32), u64(d, p + 40), u64(d, p + 48)};
        range(s.offset, s.file_size, d.size());
        if (s.file_size > s.memory_size || s.address > max_image || s.memory_size > max_image - s.address)
            throw ElfError("ELF segment size is invalid");
        if (s.type == 3) throw ElfError("ELF interpreter is not supported yet");
        if (s.type == 7) {
            if (tls || s.memory_size == 0 || s.memory_size > 256 * 1024 || s.flags != 4 ||
                s.alignment == 0 || (s.alignment & (s.alignment - 1)) != 0 || s.alignment > 65536 ||
                s.address % s.alignment != 0 || s.offset % s.alignment != 0)
                throw ElfError("Invalid or excessive ELF TLS segment");
            tls = s;
        }
        if (s.type == 2 && ++dynamics > 1) throw ElfError("Multiple dynamic tables");
        if (s.type == 1 && s.memory_size != 0) {
            load = true;
            if ((s.flags & 3) == 3) throw ElfError("Writable executable ELF segments are rejected");
            if ((s.flags & 4) == 0 || (s.flags & ~uint32_t(7)) != 0)
                throw ElfError("ELF load segment must be readable");
            if (s.alignment != 0 && ((s.alignment & (s.alignment - 1)) != 0 || s.alignment > 65536))
                throw ElfError("Invalid ELF alignment");
            if ((s.address & 4095) != (s.offset & 4095)) throw ElfError("ELF page alignment mismatch");
            for (const auto& previous : segments) {
                if (previous.type != 1 || previous.memory_size == 0) continue;
                const auto a = s.address & ~uint64_t(4095);
                const auto b = (s.address + s.memory_size + 4095) & ~uint64_t(4095);
                const auto c = previous.address & ~uint64_t(4095);
                const auto e = (previous.address + previous.memory_size + 4095) & ~uint64_t(4095);
                if (a < e && c < b) throw ElfError("Overlapping ELF load pages are rejected");
            }
            image_size = std::max(image_size, s.address + s.memory_size);
            executable |= (s.flags & 1) != 0;
        }
        segments.push_back(s);
    }
    if (tls && tls->file_size != 0) {
        bool backed = false;
        for (const auto& s : segments)
            if (s.type == 1 && tls->address >= s.address && tls->address - s.address <= s.file_size &&
                tls->file_size <= s.file_size - (tls->address - s.address) &&
                tls->offset == s.offset + tls->address - s.address) backed = true;
        if (!backed) throw ElfError("ELF TLS template must be file-backed");
    }
    if (!load || !executable) throw ElfError("ELF needs readable and executable load segments");
    for (const auto& s : segments)
        if (s.type == 2 && (!covers(s.address, s.memory_size, 4) || s.file_size == 0 || s.file_size % 16 != 0))
            throw ElfError("Dynamic table is not in a readable load segment");
}
bool ElfFile::covers(uint64_t a, uint64_t n, uint32_t flags) const {
    if (n == 0 || a > max_image || n > max_image - a) return false;
    for (const auto& s : segments)
        if (s.type == 1 && (s.flags & flags) == flags && a >= s.address &&
            a - s.address <= s.memory_size && n <= s.memory_size - (a - s.address)) return true;
    return false;
}
std::vector<uint8_t> read_elf(const std::wstring& file) {
    std::ifstream input(std::filesystem::path(file), std::ios::binary | std::ios::ate);
    if (!input) throw ElfError("Cannot open ELF file");
    const auto size = input.tellg();
    if (size < 64 || static_cast<uint64_t>(size) > ElfFile::max_file) throw ElfError("Invalid ELF file size");
    std::vector<uint8_t> data(static_cast<size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size())))
        throw ElfError("Cannot read ELF file");
    return data;
}
}
