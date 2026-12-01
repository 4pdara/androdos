#include "image.hpp"
#include <windows.h>
#include <cstring>
#include <map>

namespace androdos {
Image::Image(std::span<const uint8_t> file) {
    const ElfFile elf(file);
#if defined(ANDRODOS_ARM64)
    constexpr uint16_t machine = 183;
    constexpr uint32_t relative = 1027;
#else
    constexpr uint16_t machine = 62;
    constexpr uint32_t relative = 8;
#endif
    if (elf.machine != machine) throw ElfError("ELF machine does not match this engine build");
    size_ = static_cast<size_t>((elf.image_size + 4095) & ~uint64_t(4095));
    base_ = static_cast<uint8_t*>(VirtualAlloc(nullptr, size_, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!base_) throw ElfError("Cannot allocate ELF image");
    try {
        for (const auto& s : elf.segments)
            if (s.type == 1 && s.file_size != 0)
                std::memcpy(base_ + s.address, file.data() + s.offset, static_cast<size_t>(s.file_size));
        std::span<const uint8_t> image(base_, size_);
        std::map<uint64_t, uint64_t> tags;
        for (const auto& s : elf.segments) {
            if (s.type != 2) continue;
            bool ended = false;
            for (uint64_t offset = 0; offset < s.file_size; offset += 16) {
                const auto tag = ElfFile::u64(image, s.address + offset);
                const auto value = ElfFile::u64(image, s.address + offset + 8);
                if (tag == 0) { ended = true; break; }
                if (tag == 1) throw ElfError("ELF dependencies require a future linker milestone");
                if (tag == 22 || (tag == 30 && (value & 4) != 0)) throw ElfError("Text relocations are rejected");
                if ((tag == 12 || tag == 13 || tag == 17 || tag == 23 || tag == 25 || tag == 26 || tag == 35) && value != 0)
                    throw ElfError("ELF initialization or relocation feature is not supported yet");
                if (!tags.emplace(tag, value).second) throw ElfError("Duplicate ELF dynamic tag");
            }
            if (!ended) throw ElfError("Unterminated ELF dynamic table");
        }
        auto get = [&](uint64_t tag) { auto it = tags.find(tag); return it == tags.end() ? uint64_t(0) : it->second; };
        const auto rela = get(7), rela_size = get(8);
        if (rela_size != 0) {
            if (get(9) != 24 || rela_size % 24 != 0 || !elf.covers(rela, rela_size, 4))
                throw ElfError("Invalid ELF RELA table");
            for (uint64_t o = 0; o < rela_size; o += 24) {
                const auto target = ElfFile::u64(image, rela + o);
                const auto info = ElfFile::u64(image, rela + o + 8);
                const auto addend = ElfFile::u64(image, rela + o + 16);
                if ((info & 0xffffffff) == 0) continue;
                if ((info >> 32) != 0 || static_cast<uint32_t>(info) != relative)
                    throw ElfError("Only symbol-free RELATIVE relocations are supported yet");
                if (!elf.covers(target, 8, 2) || !elf.covers(addend, 1, 4))
                    throw ElfError("ELF relocation is outside a permitted segment");
                const auto value = reinterpret_cast<uint64_t>(base_) + addend;
                std::memcpy(base_ + target, &value, sizeof(value));
                ++relocations;
            }
        }
        const auto hash = get(4), symbols = get(6), strings = get(5), strings_size = get(10);
        if (!elf.covers(hash, 8, 4) || get(11) != 24 || strings_size == 0 || strings_size > 1024 * 1024 ||
            !elf.covers(strings, strings_size, 4)) throw ElfError("ELF symbol metadata is unsupported");
        const auto count = ElfFile::u32(image, hash + 4);
        if (count == 0 || count > 65536 || !elf.covers(symbols, uint64_t(count) * 24, 4))
            throw ElfError("Invalid ELF symbol count");
        for (uint64_t i = 0; i < count; ++i) {
            const auto symbol = symbols + i * 24;
            const auto name = ElfFile::u32(image, symbol);
            if (name >= strings_size) throw ElfError("Invalid ELF symbol name");
            const auto* text = reinterpret_cast<const char*>(base_ + strings + name);
            if (!std::memchr(text, 0, static_cast<size_t>(strings_size - name))) throw ElfError("Unterminated ELF symbol name");
            if (std::strcmp(text, "androdos_guest_entry") != 0) continue;
            const auto address = ElfFile::u64(image, symbol + 8);
            const auto length = ElfFile::u64(image, symbol + 16);
            if (entry || ElfFile::u16(image, symbol + 6) == 0 || (image[static_cast<size_t>(symbol + 4)] & 15) != 2 ||
                !elf.covers(address, length == 0 ? 1 : length, 1)) throw ElfError("Invalid probe entry symbol");
            entry = base_ + address;
        }
        if (!entry) throw ElfError("ELF does not export the experimental probe entry");
        DWORD old = 0;
        if (!VirtualProtect(base_, size_, PAGE_NOACCESS, &old)) throw ElfError("Cannot protect ELF holes");
        for (const auto& s : elf.segments) {
            if (s.type != 1 || s.memory_size == 0) continue;
            const auto start = s.address & ~uint64_t(4095);
            const auto end = (s.address + s.memory_size + 4095) & ~uint64_t(4095);
            const DWORD protection = (s.flags & 1) ? PAGE_EXECUTE_READ : (s.flags & 2) ? PAGE_READWRITE : PAGE_READONLY;
            if (!VirtualProtect(base_ + start, static_cast<SIZE_T>(end - start), protection, &old))
                throw ElfError("Cannot protect ELF segments");
        }
        if (!FlushInstructionCache(GetCurrentProcess(), base_, size_)) throw ElfError("Cannot flush instruction cache");
    } catch (...) { VirtualFree(base_, 0, MEM_RELEASE); base_ = nullptr; throw; }
}
Image::~Image() { if (base_) VirtualFree(base_, 0, MEM_RELEASE); }
}
