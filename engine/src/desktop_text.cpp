// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The checks of what an app sends to desktop_request.cpp; no Windows
// calls, so that they are tested on every host (engine/tests/desktop_tests.cpp).
#include "desktop_text.h"
#include <cwchar>
#include <cwctype>

namespace androdos {
namespace {
bool invisible(wchar_t c) {
    return c < 0x20 || (c >= 0x7f && c <= 0x9f) || c == 0xad || c == 0x61c || (c >= 0x200b && c <= 0x200f) || (c >= 0x2028 && c <= 0x202e) ||
        (c >= 0x2060 && c <= 0x2069) || c == 0xfeff;
}
}  // namespace

bool web_link(const std::string& url) {
    if (url.size() > 2048) return false;
    size_t scheme = 0;
    const auto starts = [&](const char* text) {
        size_t i = 0;
        for (; text[i]; ++i)
            if (i >= url.size() || (url[i] | 0x20) != text[i]) return false;
        scheme = i;
        return true;
    };
    // (':' and '/' have bit 0x20 set already, so the comparison is exact for them.)
    if (!starts("https://") && !starts("http://")) return false;
    for (const char c : url) {
        if (c < 0x21 || c > 0x7e) return false;
        for (const char bad : {'"', '<', '>', '`', '^', '|', '\\', '{', '}'})
            if (c == bad) return false;
    }
    size_t end = url.find_first_of("/?#", scheme);
    if (end == std::string::npos) end = url.size();
    const std::string authority = url.substr(scheme, end - scheme);
    // No user name in front of the host: "https://bank.com@evil.example" reads as the bank.
    return !authority.empty() && authority.find('@') == std::string::npos && authority[0] != ':';
}

std::wstring suggested_name(const std::wstring& name) {
    std::wstring result;
    const size_t slash = name.find_last_of(L"/\\");
    for (const wchar_t c : slash == std::wstring::npos ? name : name.substr(slash + 1)) {
        if (invisible(c)) continue;
        result += wcschr(L"<>:\"|?*", c) ? L'_' : c;
    }
    if (result.size() > 120) {  // keeps the extension
        const size_t dot = result.find_last_of(L'.');
        const std::wstring extension = dot != std::wstring::npos && result.size() - dot <= 16 ? result.substr(dot) : L"";
        result = result.substr(0, 120 - extension.size()) + extension;
    }
    while (!result.empty() && (result.back() == L'.' || result.back() == L' ')) result.pop_back();
    while (!result.empty() && result.front() == L' ') result.erase(0, 1);
    std::wstring stem = result.substr(0, result.find(L'.'));
    for (auto& c : stem) c = static_cast<wchar_t>(towupper(c));
    for (const wchar_t* device : {L"CON", L"PRN", L"AUX", L"NUL"})
        if (stem == device) result = L"_" + result;
    if (stem.size() == 4 && (stem.compare(0, 3, L"COM") == 0 || stem.compare(0, 3, L"LPT") == 0) && stem[3] >= L'0' && stem[3] <= L'9')
        result = L"_" + result;
    return result.empty() ? L"document" : result;
}

std::wstring shown_name(const std::wstring& name) {
    std::wstring result;
    for (const wchar_t c : name)
        if (!invisible(c)) result += c;
    return result.size() > 80 ? result.substr(0, 80) + L"\u2026" : result;
}

}  // namespace androdos
