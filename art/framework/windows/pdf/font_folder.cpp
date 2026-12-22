// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The device fonts for text whose font the document does not carry. PDFium
// for Android lists /system/fonts and opens the files by path (core/fxge/
// android/cfpf_skiafontmgr.cpp); here that folder is the runtime's
// system/fonts, beside this library, and nothing else is ever listed or
// opened by path. This file takes the place of core/fxcrt/fx_folder_posix.cpp
// and cfx_fileaccess_posix.cpp, and answers cfx_face.cpp's FT_Open_Face.
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include "core/fxcrt/fileaccess_iface.h"
#include "core/fxcrt/fx_folder.h"
#include "core/fxge/freetype/fx_freetype.h"
#include <windows.h>
#undef CreateFont

namespace {
constexpr char kFonts[] = "/system/fonts";
constexpr LONGLONG kLargestFont = 64 * 1024 * 1024;

const std::wstring& folder() {
    static const std::wstring path = [] {
        HMODULE module = nullptr;
        std::wstring name(32768, L'\0');
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                reinterpret_cast<const wchar_t*>(&kFonts), &module))
            return std::wstring();
        const DWORD length = GetModuleFileNameW(module, name.data(), static_cast<DWORD>(name.size()));
        if (!length || length >= name.size()) return std::wstring();
        name.resize(length);
        return name.substr(0, name.find_last_of(L"\\/") + 1) + L"system\\fonts\\";
    }();
    return path;
}

// Plain ASCII file names only: the runtime's own fonts have no others.
bool plain(const std::string& name) {
    if (name.empty() || name[0] == '.') return false;
    for (char c : name)
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') && c != '.' && c != '-' && c != '_') return false;
    return true;
}

class FontFolder : public FX_Folder {
public:
    explicit FontFolder(HANDLE find, const WIN32_FIND_DATAW& first) : find_(find), next_(first), more_(true) {}
    ~FontFolder() override { FindClose(find_); }
    bool GetNextFile(ByteString* filename, bool* is_folder) override {
        while (more_) {
            const WIN32_FIND_DATAW found = next_;
            more_ = FindNextFileW(find_, &next_) != 0;
            std::string name;
            for (const wchar_t* c = found.cFileName; *c; ++c) name += *c < 128 ? static_cast<char>(*c) : '?';
            if ((found.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) || !plain(name)) continue;
            *filename = ByteString(name.c_str());
            *is_folder = false;
            return true;
        }
        return false;
    }

private:
    HANDLE find_;
    WIN32_FIND_DATAW next_;
    bool more_;
};

// A font file, mapped once and kept: faces refer to its bytes.
struct Font {
    const FT_Byte* bytes = nullptr;
    FT_Long size = 0;
};
Font font(const std::string& name) {
    static std::mutex lock;
    static std::map<std::string, Font> fonts;
    std::lock_guard<std::mutex> guard(lock);
    auto known = fonts.find(name);
    if (known != fonts.end()) return known->second;
    Font result;
    HANDLE file = CreateFileW((folder() + std::wstring(name.begin(), name.end())).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER size{};
        if (GetFileType(file) == FILE_TYPE_DISK && GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= kLargestFont) {
            if (HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr)) {
                result.bytes = static_cast<const FT_Byte*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
                result.size = result.bytes ? static_cast<FT_Long>(size.QuadPart) : 0;
                CloseHandle(mapping);
            }
        }
        CloseHandle(file);
    }
    fonts.emplace(name, result);
    return result;
}
}  // namespace

std::unique_ptr<FX_Folder> FX_Folder::OpenFolder(const ByteString& path) {
    if (path != kFonts || folder().empty()) return nullptr;
    WIN32_FIND_DATAW first{};
    HANDLE find = FindFirstFileW((folder() + L"*").c_str(), &first);
    if (find == INVALID_HANDLE_VALUE) return nullptr;
    return std::make_unique<FontFolder>(find, first);
}

// FPDF_LoadDocument and the like take a path; documents come as descriptors.
std::unique_ptr<FileAccessIface> FileAccessIface::Create() { return nullptr; }

// cfx_face.cpp is compiled with FT_Open_Face named so.
extern "C" FT_Error AndroDosPdfOpenFace(FT_Library library, const FT_Open_Args* args, FT_Long index, FT_Face* face) {
    if (!(args->flags & FT_OPEN_PATHNAME)) return FT_Open_Face(library, args, index, face);
    const std::string path = args->pathname ? args->pathname : "", prefix = std::string(kFonts) + "/";
    if (path.compare(0, prefix.size(), prefix) != 0 || !plain(path.substr(prefix.size()))) return FT_Err_Cannot_Open_Resource;
    const Font mapped = font(path.substr(prefix.size()));
    return mapped.bytes ? FT_New_Memory_Face(library, mapped.bytes, mapped.size, index, face) : FT_Err_Cannot_Open_Resource;
}
