// Exercises pinned libdexfile + libziparchive + libartbase. No ART VM/interpreter.
#include "base/mem_map.h"
#include "dex/dex_file_loader.h"
#include "dex/dex_file-inl.h"
#include "dex/class_accessor-inl.h"
#include "dex/code_item_accessors-inl.h"
#include "dex_abi.h"
#include "memmap_abi.h"
#include "resource.h"
#include "fixtures.h"
#include "android-base/logging.h"
#include "android-base/utf8.h"
#include <windows.h>
#ifdef ERROR
#undef ERROR
#endif
#include <bcrypt.h>
#include <zlib.h>
#include <atomic>
#include <cstring>
#include <iostream>
#include <mutex>
#include <stdexcept>

extern "C" void AndroDosMemMapReadStats(AdrMemMapStats*);
namespace {
AdrDexStats stats{ADR_DEX_VERSION};
std::mutex lock;
bool started = false;
std::string last_rejection, failure;
struct Evidence {
    bool accepted = false, dex_verified = false;
    uint64_t files = 0, classes = 0, methods = 0, answers = 0;
    uint64_t file_maps = 0;
    std::string error;
};
void configure_logging() {
    // Original libbase/liblog implementation with its public logger hook.
    // Keep diagnostics off the engine's binary child-report pipe.
    android::base::SetLogger([](android::base::LogId, android::base::LogSeverity,
        const char*, const char*, unsigned, const char* message) { OutputDebugStringA(message); });
}
std::string quote(const std::string& value) {
    const char hex[] = "0123456789abcdef";
    std::string result = "\"";
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') { result += '\\'; result += static_cast<char>(c); }
        else if (c < 32) { result += "\\u00"; result += hex[c >> 4]; result += hex[c & 15]; }
        else result += static_cast<char>(c);
    }
    return result + '"';
}
Evidence inspect(art::DexFileLoader& loader) {
    Evidence out;
    std::vector<std::unique_ptr<const art::DexFile>> files;
    if (!loader.Open(/*verify=*/true, /*verify_checksum=*/true, &out.error, &files)) return out;
    if (files.empty()) { out.error = "No DEX files"; return out; }
    out.dex_verified = true;
    out.files = files.size();
    for (const auto& file : files) {
        for (uint32_t i = 0; i < file->NumClassDefs(); ++i) {
            ++out.classes;
            const auto& def = file->GetClassDef(i);
            art::ClassAccessor accessor(*file, i);
            for (const auto& method : accessor.GetMethods()) {
                ++out.methods;
                if (std::strcmp(file->GetClassDescriptor(def), "Lcom/androdos/artfixture/Bootstrap;") != 0 ||
                    std::strcmp(file->GetMethodName(method.GetIndex()), "answer") != 0) continue;
                const auto code = method.GetInstructions();
                // Inspect actual D8 instructions. This never executes Java bytecode.
                if (!code.HasCodeItem() || code.InsnsSizeInCodeUnits() != 3 ||
                    code.Insns()[0] != 0x0013 || code.Insns()[1] != 42 || code.Insns()[2] != 0x000f) {
                    out.error = "Official D8 answer bytecode differs"; return out;
                }
                ++out.answers;
            }
        }
    }
    if (out.answers != 1) { out.error = "Missing or duplicate Bootstrap.answer"; return out; }
    out.accepted = true;
    return out;
}
Evidence memory(const uint8_t* bytes, size_t size) {
    art::DexFileLoader loader(std::vector<uint8_t>(bytes, bytes + size), "androdos-fixture");
    return inspect(loader);
}
void require(bool condition, unsigned line) {
    ++stats.checks;
    if (!condition) { stats.failure_line = line; throw std::runtime_error("Original DEX acceptance failed at " + std::to_string(line)); }
}
#define CHECK(condition) require((condition), __LINE__)
void positive(const uint8_t* bytes, size_t size, size_t count) {
    const auto result = memory(bytes, size);
    CHECK(result.accepted && result.dex_verified && result.files == count && result.answers == 1);
    stats.dex_files += result.files; stats.classes += result.classes; stats.methods += result.methods;
    ++stats.positive_cases; stats.answer_bytecode_verified += result.answers;
}
void repair(std::vector<uint8_t>& bytes) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    CHECK(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA1_ALGORITHM, nullptr, 0) == 0);
    const auto result = BCryptHash(algorithm, nullptr, 0, bytes.data() + 32,
        static_cast<ULONG>(bytes.size() - 32), bytes.data() + 12, 20);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    CHECK(result == 0);
    const uint32_t checksum = adler32(adler32(0, nullptr, 0), bytes.data() + 12, static_cast<uInt>(bytes.size() - 12));
    std::memcpy(bytes.data() + 8, &checksum, sizeof(checksum));
}
void negative(const std::vector<uint8_t>& bytes, const char* reason, bool structurally_valid = false) {
    const auto result = memory(bytes.data(), bytes.size());
    last_rejection = result.error;
    CHECK(!result.accepted && result.dex_verified == structurally_valid && result.error.find(reason) != std::string::npos);
    ++stats.negative_cases;
}
void run_checks() {
    configure_logging();
    art::MemMap::Init();
    positive(fixture_dex, sizeof(fixture_dex), 1);
    positive(fixture_apk, sizeof(fixture_apk), 1);
    positive(fixture_multidex, sizeof(fixture_multidex), 2);
    std::vector<uint8_t> original(fixture_dex, fixture_dex + sizeof(fixture_dex));
    auto truncated = original; truncated.resize(16); negative(truncated, "truncated");
    auto bad = original; bad[0] = 'X'; negative(bad, "Expected valid zip or dex");
    bad = original; bad[8] ^= 1; negative(bad, "checksum");
    for (const auto& item : {std::pair<size_t, const char*>{40, "endian_tag"}, {36, "Header size is"},
            {32, "File size is"}, {52, "map"}}) {
        bad = original;
        const uint32_t value = item.first == 32 || item.first == 52 ? static_cast<uint32_t>(bad.size() + 64) : 0;
        std::memcpy(bad.data() + item.first, &value, 4); repair(bad); negative(bad, item.second);
    }
    bad = original;
    const uint8_t pattern[] = {0x13, 0, 42, 0, 0x0f, 0};
    size_t matches = 0;
    for (size_t i = 0; i + sizeof(pattern) <= bad.size(); ++i) {
        if (std::memcmp(bad.data() + i, pattern, sizeof(pattern)) == 0) { bad[i + 2] = 41; ++matches; }
    }
    CHECK(matches == 1); repair(bad); negative(bad, "bytecode differs", true);
    // Check actual ZIP decoding, independently of malformed raw DEX headers.
    bad.assign(fixture_apk, fixture_apk + sizeof(fixture_apk)); bad.resize(32);
    negative(bad, "Invalid file");
    for (unsigned i = 0; i < 64; ++i) {
        const auto result = memory(fixture_apk, sizeof(fixture_apk));
        CHECK(result.accepted && result.files == 1);
        AdrMemMapStats maps{}; AndroDosMemMapReadStats(&maps);
        CHECK(maps.live_regions == 0 && maps.live_pages == 0);
        ++stats.repeat_rounds;
    }
    AdrMemMapStats maps{}; AndroDosMemMapReadStats(&maps);
    stats.file_maps = maps.file_maps; stats.live_regions = maps.live_regions; stats.live_pages = maps.live_pages;
    CHECK(stats.positive_cases == 3 && stats.negative_cases == 9 && stats.repeat_rounds == 64);
    CHECK(stats.live_regions == 0 && stats.live_pages == 0);
    stats.passed = 1;
}
void print(const Evidence& evidence) {
    std::cout << "{\"accepted\":" << (evidence.accepted ? "true" : "false")
        << ",\"dex_verified\":" << (evidence.dex_verified ? "true" : "false")
        << ",\"dex_files\":" << evidence.files << ",\"classes\":" << evidence.classes
        << ",\"methods\":" << evidence.methods << ",\"answer_bytecode_verified\":" << (evidence.answers == 1 ? "true" : "false")
        << ",\"native_file_maps\":" << evidence.file_maps
        << ",\"verify\":true,\"verify_checksum\":true,\"java_executed\":false,\"art_vm_created\":false,\"error\":"
        << quote(evidence.error) << "}\n";
}
}
extern "C" __declspec(dllexport) int64_t AndroDosDexRunChecks(uint64_t operation) {
    if (operation != 0) return ADR_EINVAL;
    std::lock_guard guard(lock);
    if (started) return ADR_EBUSY;
    started = true;
    try { run_checks(); return 0; }
    catch (const std::exception& error) {
        failure = std::string(error.what()) + "; last rejection: " + last_rejection;
        OutputDebugStringA(failure.c_str()); return ADR_EINVAL;
    }
}
extern "C" __declspec(dllexport) void AndroDosDexReadStats(AdrDexStats* output) {
    std::lock_guard guard(lock); *output = stats;
}
#ifdef ANDRODOS_DEX_EXE
int wmain(int argc, wchar_t** argv) {
    try {
        if (argc != 2) throw std::runtime_error("DEX/APK/JAR or --self-test required");
        if (std::wcscmp(argv[1], L"--self-test") == 0) {
            const auto result = AndroDosDexRunChecks(0);
            std::cout << "{\"passed\":" << (result == 0 ? "true" : "false") << ",\"checks\":" << stats.checks
                << ",\"positive_cases\":" << stats.positive_cases << ",\"negative_cases\":" << stats.negative_cases
                << ",\"repeat_rounds\":" << stats.repeat_rounds << ",\"failure_line\":" << stats.failure_line
                << ",\"live_regions\":" << stats.live_regions << ",\"live_pages\":" << stats.live_pages
                << ",\"java_executed\":false,\"art_vm_created\":false,\"error\":" << quote(failure) << "}\n";
            return result == 0 ? 0 : 1;
        }
        art::MemMap::Init();
        configure_logging();
        std::string filename;
        if (!android::base::WideToUTF8(argv[1], &filename)) throw std::runtime_error("Invalid UTF-16 filename");
        Evidence evidence;
        { art::DexFileLoader loader{filename}; evidence = inspect(loader); }
        AdrMemMapStats maps{}; AndroDosMemMapReadStats(&maps);
        evidence.file_maps = maps.file_maps;
        if (maps.live_regions || maps.live_pages) throw std::runtime_error("File mapping leaked");
        print(evidence); return evidence.accepted ? 0 : 1;
    } catch (const std::exception& error) { Evidence evidence; evidence.error = error.what(); print(evidence); return 1; }
}
#endif
