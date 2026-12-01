#pragma once
#include "dynamic.hpp"
#include <filesystem>
#include <cstdint>
namespace androdos {
class Image;
constexpr uint64_t native_activity_magic = UINT64_C(0x41444e4154495601);
struct NativeActivityStats {
    uint64_t frames = 0, callbacks = 0, logs = 0, checksum = 0, api_errors = 0;
    uint64_t width = 0, height = 0;
};
bool native_activity_import_name(const std::string& name);
uintptr_t native_activity_import(const Symbol& symbol, const std::vector<std::string>& needed);
NativeActivityStats run_native_activity(Image& image, const std::filesystem::path& data);
int native_activity_main(const std::wstring& elf, const std::wstring& output);
int internal_child(int argc, wchar_t** argv, bool guest, bool native_activity);
}
