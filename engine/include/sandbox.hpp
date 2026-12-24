#pragma once
#include "probe.h"
#include "palette_abi.h"
#include "memmap_abi.h"
#include "dex_abi.h"
#include "vm_abi.h"
#include "framework_abi.h"
#include <windows.h>
#include <string>
#include <vector>

namespace androdos {
class Handle {
    HANDLE value_ = nullptr;
public:
    Handle() = default;
    explicit Handle(HANDLE value) : value_(value == INVALID_HANDLE_VALUE ? nullptr : value) {}
    ~Handle() { if (value_) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value_(other.value_) { other.value_ = nullptr; }
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) { reset(); value_ = other.value_; other.value_ = nullptr; }
        return *this;
    }
    HANDLE get() const { return value_; }
    void reset() { if (value_) CloseHandle(value_); value_ = nullptr; }
    explicit operator bool() const { return value_ != nullptr; }
};
struct ChildReport {
    uint64_t protocol = ANDRODOS_PROBE_MAGIC;
    uint64_t appcontainer = 0;
    uint64_t sid_match = 0;
    uint64_t guest_magic = 0;
    uint64_t relocations = 0;
    uint64_t loaded_modules = 0, symbol_relocations = 0, initializers = 0, relro_pages = 0;
    uint64_t tls_modules = 0, tls_relocations = 0, tls_workers = 0, tls_contexts = 0;
    uint64_t tls_isolation = 0, tls_cleaned = 0, tls_worker_initial = 0, tls_worker_final = 0;
    ProbeResult result{};
    GuestResourceStats resources{};
    uint64_t unlisted_handle_exposed = 0;
    uint64_t secret_environment_exposed = 0;
    AdrPaletteStats palette{};
    AdrMemMapStats art_memmap{};
    AdrDexStats art_dex{};
    AdrVmTestStats art_vm{};
    AdrFrameworkProbeStats framework{};
    AdrCompiledTestStats compiled{};  // A6: art-compiled-test
};
static_assert(sizeof(AdrVmTestStats) == 104);
static_assert(sizeof(AdrFrameworkProbeStats) == 104);
static_assert(sizeof(AdrCompiledTestStats) == 168);
static_assert(sizeof(ChildReport) == 1336);
static_assert(sizeof(AdrDexStats) == 112);
static_assert(sizeof(AdrMemMapStats) == 96);
std::wstring widen(const std::string& text);
std::string narrow(const std::wstring& text);
std::wstring executable_path();
std::wstring process_sid(HANDLE process);
int internal_child(int argc, wchar_t** argv, bool guest);
int self_test(const std::wstring& guest_file);
// A6 M1/M-a: compiled code of a Windows dex2oat odex, run in the AppContainer.
int art_compiled_test(const std::wstring& runtime, const std::wstring& compiled, const std::string& jar_sha256,
                      const std::string& odex_sha256, const std::string& keyless_odex_sha256);
int art_java_test(const std::wstring& runtime, const std::wstring& apk, const std::string& expected_sha256,
                  const std::wstring& framework = L"", const std::string& framework_sha256 = "");
// APK is one APK file, or a folder holding an app's base.apk and its split
// APKs (as a phone stores an app installed from Google Play); `splits` adds
// split APK files to a base APK file (art/framework/SPLIT-APK.md).
// `system_apps` is a folder of system apps and their configuration, pinned
// by the SHA-256 of its manifest (art/framework/SYSTEM-APPS.md).
// `window_mode` is the app's window mode (auto, phone, tablet, regular,
// fullscreen; empty: the window as before modes, nothing saved), see
// art/framework/WINDOW-HOST.md "Window modes". `start_hidden`: without a
// window, behind its icon (art/framework/BACKGROUND-HOST.md "Woken").
// `block_ads`: the app does not find ad servers (docs/ADS.md), but those of
// `kept_ads`, domains with commas between them.
// system-start: the system apps that stay run without an app (see `stays` in the manifest).
int system_start(const std::wstring& runtime, const std::wstring& framework, const std::string& framework_sha256,
                 const std::wstring& data_root, const std::wstring& system_apps, const std::string& system_apps_sha256);
// Sites that an app does not find (docs/SITES.md): kinds of site_lists.hpp with commas between them, the user's own lists of
// domains likewise, and YouTube's restricted mode.
struct BlockedSites { std::wstring kinds, allowed, refused; bool safe_youtube = false; };
// One of the words of site_lists.hpp, or several with commas between them; and domains likewise.
bool site_kinds(const std::wstring& words);
bool plain_domains(const std::wstring& names);
int run_app(const std::wstring& runtime, const std::wstring& apk, const std::wstring& framework,
            const std::string& framework_sha256, const std::wstring& data_root, const std::wstring& app_id,
            bool internet = false, const std::vector<std::wstring>& splits = {},
            const std::wstring& system_apps = L"", const std::string& system_apps_sha256 = "",
            const std::wstring& window_mode = L"", bool start_hidden = false, bool block_ads = false,
            const std::wstring& kept_ads = L"", const BlockedSites& sites = {});
// A domain that --keep-ads-of takes.
bool plain_domain(const std::wstring& name);
// The hub between the apps of data_root and the system apps' own processes
// (art/framework/SYSTEM-APPS.md "Processes of their own"): run_app starts it;
// it ends by itself.
int system_host(const std::wstring& runtime, const std::wstring& framework, const std::string& framework_sha256, const std::wstring& data_root,
                const std::wstring& system_apps, const std::string& system_apps_sha256);
// One system user's process, for the hub that started it.
int system_app(const std::wstring& runtime, const std::wstring& framework, const std::string& framework_sha256, const std::wstring& data_root,
               const std::wstring& system_apps, const std::string& system_apps_sha256, unsigned system_user, unsigned process);
// The window modes run-app takes (--window MODE).
bool valid_window_mode(const std::wstring& mode);
// gpu-diagnose RUNTIME: adapters, Direct3D 11 and ANGLE displays outside and
// inside an AppContainer, as one JSON object (gpu_diagnose.cpp).
int gpu_diagnose(const std::wstring& runtime);
int gpu_diagnose_child(int argc, wchar_t** argv);
std::string gpu_diagnose_probe(const std::wstring& angle_directory);
}
