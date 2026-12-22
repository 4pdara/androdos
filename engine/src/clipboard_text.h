// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Text between Android's clipboard and Windows' (tested in engine/tests/notification_tests.cpp).
#pragma once
#include <string>

namespace androdos {

// Lines end with \r\n in Windows' text, which ends at the first NUL.
inline std::wstring to_windows_lines(const std::wstring& text) {
    std::wstring out;
    for (size_t i = 0; i < text.size() && text[i]; ++i) {
        if (text[i] == L'\n' && (i == 0 || text[i - 1] != L'\r')) out += L'\r';
        out += text[i];
    }
    return out;
}

inline std::wstring from_windows_lines(const std::wstring& text) {
    std::wstring out;
    for (size_t i = 0; i < text.size(); ++i)
        if (text[i] != L'\r' || i + 1 == text.size() || text[i + 1] != L'\n') out += text[i];
    return out;
}

}  // namespace androdos
