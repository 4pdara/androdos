#pragma once
#include <cstdint>
#include <span>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace androdos {
struct ElfError : std::runtime_error { using std::runtime_error::runtime_error; };
struct Segment {
    uint32_t type, flags;
    uint64_t offset, address, file_size, memory_size, alignment;
};
class ElfFile {
public:
    static constexpr uint64_t max_file = 32 * 1024 * 1024;
    static constexpr uint64_t max_image = 64 * 1024 * 1024;
    explicit ElfFile(std::span<const uint8_t> bytes);
    uint16_t machine = 0;
    uint64_t image_size = 0;
    uint64_t entry = 0;
    std::vector<Segment> segments;
    std::optional<Segment> tls;
    bool covers(uint64_t address, uint64_t size, uint32_t required_flags = 0) const;
    static uint16_t u16(std::span<const uint8_t> data, uint64_t offset);
    static uint32_t u32(std::span<const uint8_t> data, uint64_t offset);
    static uint64_t u64(std::span<const uint8_t> data, uint64_t offset);
    static void range(uint64_t offset, uint64_t length, uint64_t total);
};
std::vector<uint8_t> read_elf(const std::wstring& file);
}
