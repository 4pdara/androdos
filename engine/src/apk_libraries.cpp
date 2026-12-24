// SPDX-License-Identifier: Apache-2.0
#include "apk_libraries.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <set>
#include <stdexcept>

namespace androdos {
namespace {
constexpr uint64_t kLargestLibrary = 512ull << 20, kLargestList = 64ull << 20, kLargestApk = 0xffffffffull;
constexpr size_t kMostLibraries = 1000;

[[noreturn]] void bad(const char* what) { throw std::runtime_error(std::string("APK: ") + what); }

uint32_t u16(const uint8_t* at) { return static_cast<uint32_t>(at[0] | at[1] << 8); }
uint32_t u32(const uint8_t* at) { return u16(at) | u16(at + 2) << 16; }

uint32_t crc32(const std::vector<uint8_t>& bytes) {
    static const auto table = [] {
        std::array<std::array<uint32_t, 256>, 4> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int bit = 0; bit < 8; ++bit) c = c & 1 ? c >> 1 ^ 0xedb88320u : c >> 1;
            t[0][i] = c;
        }
        for (uint32_t i = 0; i < 256; ++i)
            for (size_t k = 1; k < 4; ++k) t[k][i] = t[k - 1][i] >> 8 ^ t[0][t[k - 1][i] & 255];
        return t;
    }();
    uint32_t c = ~0u;
    size_t i = 0;
    for (; i + 4 <= bytes.size(); i += 4) {
        c ^= u32(&bytes[i]);
        c = table[3][c & 255] ^ table[2][c >> 8 & 255] ^ table[1][c >> 16 & 255] ^ table[0][c >> 24];
    }
    for (; i < bytes.size(); ++i) c = c >> 8 ^ table[0][(c ^ bytes[i]) & 255];
    return ~c;
}

// The bits of a deflate stream, the lowest first. Past the end it gives zeros, and `taken` finds that out.
class Bits {
public:
    Bits(const uint8_t* data, size_t length) : data_(data), length_(length) {}
    uint32_t peek(unsigned count) {
        while (held_ < count) {
            hold_ |= static_cast<uint64_t>(at_ < length_ ? data_[at_] : 0) << held_;
            ++at_;
            held_ += 8;
        }
        return static_cast<uint32_t>(hold_ & ((1ull << count) - 1));
    }
    void drop(unsigned count) {
        hold_ >>= count;
        held_ -= count;
        if (at_ > length_ && (at_ - length_) * 8 > held_) bad("cut off data");
    }
    uint32_t take(unsigned count) {
        const uint32_t value = peek(count);
        drop(count);
        return value;
    }
    // To the next whole byte; then `count` bytes.
    const uint8_t* bytes(size_t count) {
        drop(held_ % 8);
        const size_t from = at_ - held_ / 8;
        if (from > length_ || count > length_ - from) bad("cut off data");
        at_ = from + count;
        hold_ = 0;
        held_ = 0;
        return data_ + from;
    }

private:
    const uint8_t* data_;
    size_t length_, at_ = 0;
    uint64_t hold_ = 0;
    unsigned held_ = 0;
};

// A Huffman code: one table of 2^15 entries (symbol << 4 | length); 0: no code.
class Code {
public:
    void make(const uint8_t* lengths, size_t count) {
        std::array<uint32_t, 16> of_length{}, next{};
        for (size_t i = 0; i < count; ++i) ++of_length[lengths[i]];
        of_length[0] = 0;
        width_ = 15;
        while (width_ > 1 && !of_length[width_]) --width_;
        uint32_t code = 0;
        for (unsigned length = 1; length <= 15; ++length) {
            code = (code + of_length[length - 1]) << 1;
            next[length] = code;
            if (code + of_length[length] > 1u << length) bad("a wrong code");
        }
        table_.assign(size_t{1} << width_, 0);
        for (size_t symbol = 0; symbol < count; ++symbol) {
            const unsigned length = lengths[symbol];
            if (!length) continue;
            uint32_t value = next[length]++, turned = 0;
            for (unsigned bit = 0; bit < length; ++bit, value >>= 1) turned = turned << 1 | (value & 1);
            for (size_t i = turned; i < table_.size(); i += size_t{1} << length) table_[i] = static_cast<uint16_t>(symbol << 4 | length);
        }
    }
    uint32_t read(Bits& bits) const {
        const uint32_t entry = table_[bits.peek(width_)];
        if (!entry) bad("a wrong code");
        bits.drop(entry & 15);
        return entry >> 4;
    }

private:
    unsigned width_ = 1;
    std::vector<uint16_t> table_;
};

struct Range { uint16_t base; uint8_t extra; };
constexpr std::array<Range, 29> kLengths{{{3, 0}, {4, 0}, {5, 0}, {6, 0}, {7, 0}, {8, 0}, {9, 0}, {10, 0}, {11, 1}, {13, 1}, {15, 1}, {17, 1}, {19, 2},
    {23, 2}, {27, 2}, {31, 2}, {35, 3}, {43, 3}, {51, 3}, {59, 3}, {67, 4}, {83, 4}, {99, 4}, {115, 4}, {131, 5}, {163, 5}, {195, 5}, {227, 5}, {258, 0}}};
constexpr std::array<Range, 30> kDistances{{{1, 0}, {2, 0}, {3, 0}, {4, 0}, {5, 1}, {7, 1}, {9, 2}, {13, 2}, {17, 3}, {25, 3}, {33, 4}, {49, 4}, {65, 5},
    {97, 5}, {129, 6}, {193, 6}, {257, 7}, {385, 7}, {513, 8}, {769, 8}, {1025, 9}, {1537, 9}, {2049, 10}, {3073, 10}, {4097, 11}, {6145, 11},
    {8193, 12}, {12289, 12}, {16385, 13}, {24577, 13}}};

void read_codes(Bits& bits, Code& literals, Code& distances) {
    constexpr std::array<uint8_t, 19> kOrder{16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    const size_t literal_count = bits.take(5) + 257, distance_count = bits.take(5) + 1, order_count = bits.take(4) + 4;
    if (literal_count > 286 || distance_count > 30) bad("a wrong code");
    std::array<uint8_t, 320> lengths{};
    for (size_t i = 0; i < order_count; ++i) lengths[kOrder[i]] = static_cast<uint8_t>(bits.take(3));
    Code code;
    code.make(lengths.data(), 19);
    lengths.fill(0);
    for (size_t i = 0; i < literal_count + distance_count;) {
        const uint32_t symbol = code.read(bits);
        if (symbol < 16) { lengths[i++] = static_cast<uint8_t>(symbol); continue; }
        if (symbol == 16 && !i) bad("a wrong code");
        const uint8_t value = symbol == 16 ? lengths[i - 1] : uint8_t{0};
        const size_t times = symbol == 16 ? bits.take(2) + 3 : symbol == 17 ? bits.take(3) + 3 : bits.take(7) + 11;
        if (times > literal_count + distance_count - i) bad("a wrong code");
        for (size_t k = 0; k < times; ++k) lengths[i++] = value;
    }
    literals.make(lengths.data(), literal_count);
    distances.make(lengths.data() + literal_count, distance_count);
}
}

std::vector<uint8_t> inflate_raw(const uint8_t* data, size_t length, size_t size) {
    std::vector<uint8_t> out(size);
    size_t at = 0;
    Bits bits(data, length);
    for (bool last = false; !last;) {
        last = bits.take(1) != 0;
        const uint32_t kind = bits.take(2);
        if (kind == 0) {
            const uint8_t* head = bits.bytes(4);
            const uint32_t count = u16(head);
            if ((count ^ 0xffff) != u16(head + 2) || count > size - at) bad("a wrong block");
            const uint8_t* from = bits.bytes(count);
            std::copy(from, from + count, out.begin() + static_cast<std::ptrdiff_t>(at));
            at += count;
            continue;
        }
        if (kind == 3) bad("a wrong block");
        Code literals, distances;
        if (kind == 1) {
            std::array<uint8_t, 288> lengths{};
            for (size_t i = 0; i < 288; ++i) lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            literals.make(lengths.data(), 288);
            lengths.fill(5);
            distances.make(lengths.data(), 30);
        } else read_codes(bits, literals, distances);
        for (;;) {
            const uint32_t symbol = literals.read(bits);
            if (symbol < 256) {
                if (at == size) bad("more data than listed");
                out[at++] = static_cast<uint8_t>(symbol);
                continue;
            }
            if (symbol == 256) break;
            if (symbol - 257 >= kLengths.size()) bad("a wrong length");
            const auto& run = kLengths[symbol - 257];
            const size_t count = run.base + bits.take(run.extra);
            const uint32_t which = distances.read(bits);
            if (which >= kDistances.size()) bad("a wrong distance");
            const size_t distance = kDistances[which].base + bits.take(kDistances[which].extra);
            if (distance > at || count > size - at) bad("a wrong distance");
            for (size_t k = 0; k < count; ++k, ++at) out[at] = out[at - distance];
        }
    }
    if (at != size) bad("less data than listed");
    return out;
}

size_t unpack_apk_libraries(const std::filesystem::path& apk, const std::string& abi,
                            const std::function<void(const std::string&, const std::vector<uint8_t>&)>& place) {
    std::ifstream file(apk, std::ios::binary);
    file.seekg(0, std::ios::end);
    const auto end = static_cast<int64_t>(file.tellg());
    if (!file || end < 22 || static_cast<uint64_t>(end) > kLargestApk) bad("cannot read the file");
    const auto whole = static_cast<uint64_t>(end);
    const auto read = [&](uint64_t at, uint64_t count) {
        if (at > whole || count > whole - at) bad("a place outside the file");
        std::vector<uint8_t> bytes(static_cast<size_t>(count));
        file.seekg(static_cast<std::streamoff>(at));
        if (count && !file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(count))) bad("cannot read the file");
        return bytes;
    };
    // The end record, with a comment of up to 64 KB after it.
    const uint64_t tail_at = whole - std::min<uint64_t>(whole, 22 + 0xffff);
    const auto tail = read(tail_at, whole - tail_at);
    size_t record = tail.size() - 22;
    while (u32(&tail[record]) != 0x06054b50 || record + 22 + u16(&tail[record + 20]) != tail.size()) if (!record--) bad("no list of files");
    const uint32_t count = u16(&tail[record + 10]), list_size = u32(&tail[record + 12]);
    if (list_size > kLargestList) bad("a list of files that is too long");
    const auto files = read(u32(&tail[record + 16]), list_size);
    const std::string prefix = "lib/" + abi + "/";
    std::set<std::string> placed;
    size_t at = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (files.size() - at < 46 || u32(&files[at]) != 0x02014b50) bad("a wrong list of files");
        const uint8_t* entry = &files[at];
        const size_t name_size = u16(entry + 28), entry_size = 46 + name_size + u16(entry + 30) + u16(entry + 32);
        if (files.size() - at < entry_size) bad("a wrong list of files");
        at += entry_size;
        const std::string path(reinterpret_cast<const char*>(entry + 46), name_size);
        if (path.compare(0, prefix.size(), prefix) != 0) continue;
        const std::string name = path.substr(prefix.size());
        if (name.size() < 4 || name.size() > 120 || name.compare(name.size() - 3, 3, ".so") != 0 || name.front() == '.' ||
            !std::all_of(name.begin(), name.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || c == '+'; }))
            continue;  // no library, as the package installer sees it
        std::string key = name;
        std::transform(key.begin(), key.end(), key.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
        if (!placed.insert(key).second) bad("a library listed twice");
        if (placed.size() > kMostLibraries) bad("too many libraries");
        const uint32_t method = u16(entry + 10), packed = u32(entry + 20), size = u32(entry + 24);
        if ((u16(entry + 8) & 1) || (method != 0 && method != 8) || size > kLargestLibrary || (method == 0 && packed != size)) bad("a library in an unknown form");
        const uint64_t local = u32(entry + 42);
        const auto head = read(local, 30);
        if (u32(head.data()) != 0x04034b50) bad("a wrong list of files");
        auto bytes = read(local + 30 + u16(&head[26]) + u16(&head[28]), packed);
        if (method == 8) bytes = inflate_raw(bytes.data(), bytes.size(), size);
        if (crc32(bytes) != u32(entry + 16)) bad("a library that is not as listed");
        place(name, bytes);
    }
    return placed.size();
}
}
