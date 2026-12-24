// SPDX-License-Identifier: Apache-2.0
// apk_libraries.h against an archive made here. With a file and a folder as
// arguments it unpacks that APK's x86_64 libraries, to compare with another tool.
#include "../src/apk_libraries.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <stdexcept>

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAILED: %s\n", what); std::exit(1); }
}
template <typename F>
static bool refused(F f) {
    try { f(); } catch (const std::runtime_error&) { return true; }
    return false;
}
static void put(std::string& out, uint64_t value, int bytes) { for (int i = 0; i < bytes; ++i) out += static_cast<char>(value >> 8 * i & 255); }

struct File { std::string name, data; uint32_t method, size, crc; };
static std::string archive(const std::vector<File>& files, const std::string& comment = "") {
    std::string out, list;
    for (const auto& f : files) {
        const auto at = static_cast<uint32_t>(out.size());
        put(out, 0x04034b50, 4); put(out, 20, 2); put(out, 0, 2); put(out, f.method, 2); put(out, 0, 4); put(out, f.crc, 4);
        put(out, static_cast<uint32_t>(f.data.size()), 4); put(out, f.size, 4); put(out, static_cast<uint32_t>(f.name.size()), 2); put(out, 3, 2);
        out += f.name + "pad" + f.data;
        put(list, 0x02014b50, 4); put(list, 20, 2); put(list, 20, 2); put(list, 0, 2); put(list, f.method, 2); put(list, 0, 4); put(list, f.crc, 4);
        put(list, static_cast<uint32_t>(f.data.size()), 4); put(list, f.size, 4); put(list, static_cast<uint32_t>(f.name.size()), 2);
        put(list, 0, 4); put(list, 0, 8); put(list, at, 4);
        list += f.name;
    }
    const auto start = static_cast<uint32_t>(out.size());
    out += list;
    put(out, 0x06054b50, 4); put(out, 0, 4); put(out, static_cast<uint32_t>(files.size()), 2); put(out, static_cast<uint32_t>(files.size()), 2);
    put(out, static_cast<uint32_t>(list.size()), 4); put(out, start, 4); put(out, static_cast<uint32_t>(comment.size()), 2);
    return out + comment;
}

int main(int argc, char** argv) {
    if (argc == 3) {
        const auto count = androdos::unpack_apk_libraries(argv[1], "x86_64", [&](const std::string& name, const Bytes& bytes) {
            std::ofstream(fs::path(argv[2]) / name, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        });
        std::printf("%zu libraries\n", count);
        return 0;
    }
    // Deflate: a fixed block made by zlib, a stored one, and what is wrong (dynamic blocks: real APKs, with two arguments).
    const uint8_t fixed[] = {0xcb, 0x48, 0xcd, 0xc9, 0xc9, 0x57, 0xc8, 0x40, 0x27, 0x01};  // "hello hello hello hello"
    const std::string hello = "hello hello hello hello";
    const auto text = androdos::inflate_raw(fixed, sizeof fixed, hello.size());
    check(std::string(text.begin(), text.end()) == hello, "a fixed block");
    const uint8_t stored[] = {1, 3, 0, 0xfc, 0xff, 'a', 'b', 'c'};
    check(androdos::inflate_raw(stored, sizeof stored, 3) == Bytes({'a', 'b', 'c'}), "a stored block");
    check(refused([&] { androdos::inflate_raw(fixed, sizeof fixed, hello.size() - 1); }), "more than listed");
    check(refused([&] { androdos::inflate_raw(fixed, sizeof fixed, hello.size() + 1); }), "less than listed");
    for (size_t cut = 0; cut < sizeof fixed; ++cut) check(refused([&] { androdos::inflate_raw(fixed, cut, hello.size()); }), "cut off");
    // Any change of a byte ends in data or a refusal, never outside the buffers (the sanitizers watch).
    for (size_t at = 0; at < sizeof fixed; ++at)
        for (int value = 0; value < 256; ++value) {
            Bytes changed(fixed, fixed + sizeof fixed);
            changed[at] = static_cast<uint8_t>(value);
            refused([&] { androdos::inflate_raw(changed.data(), changed.size(), hello.size()); });
        }

    const auto file = fs::temp_directory_path() / "androdos-apk-libraries-test.apk";
    std::map<std::string, std::string> found;
    const auto run = [&](const std::string& bytes) {
        std::ofstream(file, std::ios::binary | std::ios::trunc).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        found.clear();
        return androdos::unpack_apk_libraries(file, "x86_64", [&](const std::string& name, const Bytes& data) { found[name] = std::string(data.begin(), data.end()); });
    };
    const File abc{"lib/x86_64/libabc.so", "abc", 0, 3, 0x352441c2};
    const File packed{"lib/x86_64/libhello.so", std::string(reinterpret_cast<const char*>(fixed), sizeof fixed), 8, static_cast<uint32_t>(hello.size()), 0x8d3d51e3};
    check(run(archive({{"classes.dex", "abc", 0, 3, 0}, abc, {"lib/arm64-v8a/libabc.so", "abc", 0, 3, 0}, {"lib/x86_64/../../x.so", "abc", 0, 3, 0},
        {"lib/x86_64/readme.txt", "abc", 0, 3, 0}, packed}, "a comment")) == 2, "two libraries");
    check(found["libabc.so"] == "abc" && found["libhello.so"] == hello, "their bytes");
    check(run(archive({})) == 0, "none");
    auto wrong = abc;
    wrong.crc ^= 1;
    check(refused([&] { run(archive({wrong})); }), "another checksum");
    wrong = abc;
    wrong.method = 12;
    check(refused([&] { run(archive({wrong})); }), "an unknown method");
    wrong = abc;
    wrong.name = "lib/x86_64/LIBABC.so";
    check(refused([&] { run(archive({abc, wrong})); }), "twice");
    check(refused([&] { run("no archive, but a text that is long enough"); }), "no archive");
    const auto good = archive({abc, packed});
    for (size_t cut = 0; cut < good.size(); ++cut) check(refused([&] { run(good.substr(0, cut)); }), "a cut off archive");
    for (size_t at = 0; at < good.size(); ++at)
        for (const int flip : {1, 0x80, 0xff}) {
            auto changed = good;
            changed[at] = static_cast<char>(changed[at] ^ flip);
            refused([&] { run(changed); });
        }
    fs::remove(file);
    std::puts("apk libraries: all checks passed");
}
