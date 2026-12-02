#pragma once
#include "probe.h"
#include "palette_abi.h"
#include "memmap_abi.h"
#include "dex_abi.h"
#include <windows.h>
#include <string>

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
};
static_assert(sizeof(ChildReport) == 960);
static_assert(sizeof(AdrDexStats) == 112);
static_assert(sizeof(AdrMemMapStats) == 96);
std::wstring widen(const std::string& text);
std::string narrow(const std::wstring& text);
std::wstring executable_path();
std::wstring process_sid(HANDLE process);
int internal_child(int argc, wchar_t** argv, bool guest);
int self_test(const std::wstring& guest_file);
}
