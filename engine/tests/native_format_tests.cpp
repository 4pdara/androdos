#include "dynamic.hpp"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <functional>
#include <iostream>
using namespace androdos;
namespace {
void put(std::vector<uint8_t>& bytes, uint64_t at, uint64_t value, unsigned width) {
    ElfFile::range(at, width, bytes.size());
    for (unsigned i = 0; i < width; ++i) bytes[static_cast<size_t>(at + i)] = static_cast<uint8_t>(value >> (8 * i));
}
uint64_t file_offset(const std::vector<uint8_t>& bytes, uint64_t address, uint64_t length = 1) {
    const ElfFile elf(bytes);
    for (const auto& s : elf.segments)
        if (s.type == 1 && address >= s.address && address - s.address <= s.file_size &&
            length <= s.file_size - (address - s.address)) return s.offset + address - s.address;
    throw std::runtime_error("Test address is not file-backed");
}
uint64_t tag(const std::vector<uint8_t>& bytes, uint64_t key) {
    const ElfFile elf(bytes);
    for (const auto& s : elf.segments) if (s.type == 2)
        for (uint64_t n = 0; n + 16 <= s.file_size; n += 16) {
            const auto at = s.offset + n, kind = ElfFile::u64(bytes, at);
            if (kind == key) return at;
            if (kind == 0) break;
        }
    throw std::runtime_error("NDK fixture lacks required dynamic tag " + std::to_string(key));
}
struct Temporary {
    std::filesystem::path path;
    Temporary() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        for (unsigned n = 0; n != 100; ++n) {
            auto candidate = std::filesystem::temp_directory_path() /
                ("androdos-native-format-" + std::to_string(stamp) + "-" + std::to_string(n));
            if (std::filesystem::create_directory(candidate)) { path = std::move(candidate); return; }
        }
        throw std::runtime_error("Cannot allocate a fresh test directory");
    }
    ~Temporary() { std::error_code error; std::filesystem::remove_all(path, error); }
};
}
int main(int argc, char** argv) {
    if (argc != 3) { std::cerr << "ACTUAL_NDK_LIBRARY TEST_ONLY_VERSIONED_LIBRARY required\n"; return 2; }
    unsigned checks = 0;
    auto require = [&](bool good, const char* name) {
        if (!good) throw std::runtime_error(std::string("Failed: ") + name);
        ++checks;
    };
    auto reject = [&](const char* name, const std::string& reason, const std::function<void()>& action) {
        try { action(); }
        catch (const ElfError& error) {
            if (std::string(error.what()).find(reason) == std::string::npos)
                throw std::runtime_error(std::string(name) + " rejected for wrong reason: " + error.what());
            ++checks; return;
        }
        throw std::runtime_error(std::string("Malformed input accepted: ") + name);
    };
    try {
        // Inspect the official NDK library shipped in the actual signed APK.
        {
            const std::filesystem::path actual_path(argv[1]);
            const auto actual = read_elf(actual_path.wstring());
            const ElfFile actual_elf(actual);
            const DynamicInfo d(actual, actual_elf, true);
            require(d.exports.contains("ANativeActivity_onCreate"), "actual NDK entry");
            require(d.needed.size() == 2 &&
                std::find(d.needed.begin(), d.needed.end(), "libandroid.so") != d.needed.end() &&
                std::find(d.needed.begin(), d.needed.end(), "liblog.so") != d.needed.end(), "actual NDK providers");
            std::vector<std::string> expected = {"ANativeWindow_getWidth", "ANativeWindow_getHeight",
                "ANativeWindow_getFormat", "ANativeWindow_lock", "ANativeWindow_unlockAndPost", "__android_log_write"};
            std::vector<std::string> found;
            for (const auto& symbol : d.symbols) if (symbol.section == 0 && !symbol.name.empty()) {
                require(symbol.version.empty() && symbol.version_library.empty(), "official NDK baseline unversioned");
                require(std::find(expected.begin(), expected.end(), symbol.name) != expected.end(), "actual NDK finite API");
                found.push_back(symbol.name);
            }
            std::sort(expected.begin(), expected.end()); std::sort(found.begin(), found.end());
            require(found == expected, "actual NDK exact six imports");
            const auto graph = ModuleSet::read(actual_path, true);
            require(graph.files.size() == 1 && graph.initialization_order == std::vector<size_t>{0}, "actual built-in providers");
        }
        // This second input uses parser-only synthetic versioned providers, never runtime execution.
        const std::filesystem::path fixture(argv[2]);
        const auto bytes = read_elf(fixture.wstring());
        const ElfFile elf(bytes);
        const DynamicInfo parsed(bytes, elf, true);
        require(parsed.exports.contains("ANativeActivity_onCreate"), "standard NativeActivity entry");
        require(parsed.needed.size() == 2 &&
            std::find(parsed.needed.begin(), parsed.needed.end(), "libandroid.so") != parsed.needed.end() &&
            std::find(parsed.needed.begin(), parsed.needed.end(), "liblog.so") != parsed.needed.end(), "normal NDK dependencies");
        unsigned imports = 0;
        for (const auto& symbol : parsed.symbols) if (symbol.section == 0 && !symbol.name.empty()) {
            require((symbol.version_library == "libandroid.so" && symbol.version == "LIBANDROID") ||
                (symbol.version_library == "liblog.so" && symbol.version == "LIBLOG"), "typed version provider");
            ++imports;
        }
        require(imports >= 6, "fixture exercises multiple native imports");
        const auto graph = ModuleSet::read(fixture, true);
        require(graph.files.size() == 1 && graph.initialization_order == std::vector<size_t>{0}, "built-in providers do not load sibling files");
        reject("probe-version-rejection", "Versioned ELF is outside the probe ABI", [&] { const DynamicInfo old(bytes, elf); });
        const auto need_tag = tag(bytes, 0x6ffffffe), count_tag = tag(bytes, 0x6fffffff);
        const auto need_address = ElfFile::u64(bytes, need_tag + 8);
        const auto need = file_offset(bytes, need_address, 16);
        const auto aux = file_offset(bytes, need_address + ElfFile::u32(bytes, need + 8), 16);
        const auto strings = ElfFile::u64(bytes, tag(bytes, 5) + 8);
        const auto provider = file_offset(bytes, strings + ElfFile::u32(bytes, need + 4));
        const auto version = file_offset(bytes, strings + ElfFile::u32(bytes, aux + 8));
        const auto versym = file_offset(bytes, ElfFile::u64(bytes, tag(bytes, 0x6ffffff0) + 8), parsed.symbols.size() * 2);
        size_t imported_index = 1;
        while (imported_index < parsed.symbols.size() && parsed.symbols[imported_index].version.empty()) ++imported_index;
        require(imported_index < parsed.symbols.size(), "versioned import test target");
        auto mutate = [&](const char* name, const char* reason, const std::function<void(std::vector<uint8_t>&)>& edit) {
            auto bad = bytes; edit(bad);
            reject(name, reason, [&] { const ElfFile altered(bad); const DynamicInfo d(bad, altered, true); });
        };
        mutate("verneed-version", "Unsupported native ELF version provider", [&](auto& b) { put(b, need, 2, 2); });
        mutate("verneed-provider", "Unsupported native ELF version provider", [&](auto& b) { b[provider] = 'x'; });
        mutate("verneed-name", "Invalid or unsupported native symbol version", [&](auto& b) { b[version] = 'X'; });
        mutate("verneed-hash", "Invalid or unsupported native symbol version", [&](auto& b) { b[aux] ^= 1; });
        mutate("verneed-flags", "Invalid or unsupported native symbol version", [&](auto& b) { put(b, aux + 4, 2, 2); });
        mutate("verneed-zero-count", "Incomplete native ELF version requirements", [&](auto& b) { put(b, count_tag + 8, 0, 8); });
        mutate("verneed-excess-count", "Incomplete native ELF version requirements", [&](auto& b) { put(b, count_tag + 8, 9, 8); });
        mutate("verneed-zero-aux-count", "Unsupported native ELF version provider", [&](auto& b) { put(b, need + 2, 0, 2); });
        mutate("verneed-aux-offset", "Unsupported native ELF version provider", [&](auto& b) { put(b, need + 8, 15, 4); });
        mutate("verneed-aux-chain", "Invalid version auxiliary chain", [&](auto& b) { put(b, aux + 12, 4, 4); });
        mutate("verneed-chain", "Invalid version requirement chain", [&](auto& b) { put(b, need + 12, 4, 4); });
        mutate("versym-unknown", "Unsupported symbol version index", [&](auto& b) { put(b, versym + imported_index * 2, 65, 2); });
        mutate("versym-hidden", "Unsupported symbol version index", [&](auto& b) { put(b, versym + imported_index * 2, 0x8002, 2); });
        auto unsupported = bytes;
        const auto soname = tag(unsupported, 14);
        const auto soname_offset = ElfFile::u64(unsupported, soname + 8);
        require(parsed.soname != "libandroid.so" && parsed.soname != "liblog.so" && !parsed.soname.empty(), "distinct root SONAME");
        put(unsupported, soname, 1, 8);
        require(ElfFile::u64(unsupported, soname + 8) == soname_offset, "preserved extra dependency string");
        Temporary temporary;
        const auto bad_path = temporary.path / "unsupported.so";
        { std::ofstream output(bad_path, std::ios::binary);
          output.write(reinterpret_cast<const char*>(unsupported.data()), static_cast<std::streamsize>(unsupported.size()));
          if (!output) throw std::runtime_error("Cannot write dependency mutation"); }
        reject("native-unsupported-needed", "Unsupported NativeActivity system dependency", [&] { (void)ModuleSet::read(bad_path, true); });
        std::cout << "NativeActivity actual NDK baseline and parser-only versioned checks passed: " << checks << "\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << "\n"; return 1; }
}
