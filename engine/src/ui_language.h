// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The language of what the engine asks the user in windows of its own.
#pragma once
#include <string>

namespace androdos {

enum class UiLanguage { Hebrew, English, French };

// chosen: ANDRODOS_UI_LANGUAGE ("he", "en", "fr"), which the manager sets to
// its own language (src/AndroDos.Core/Languages/UiLanguages.cs). Without it (an
// older manager, a command line) the language of Windows decides: its primary
// language identifier. Any other language: English.
inline UiLanguage ui_language_of(const std::wstring& chosen, unsigned windows) {
    if (chosen == L"he") return UiLanguage::Hebrew;
    if (chosen == L"en") return UiLanguage::English;
    if (chosen == L"fr") return UiLanguage::French;
    return windows == 0x0d ? UiLanguage::Hebrew : windows == 0x0c ? UiLanguage::French : UiLanguage::English;
}

UiLanguage ui_language();

inline const wchar_t* ui_text(UiLanguage language, const wchar_t* hebrew, const wchar_t* english, const wchar_t* french) {
    return language == UiLanguage::Hebrew ? hebrew : language == UiLanguage::French ? french : english;
}

// Windows' message box on top of the app, right to left in Hebrew, its buttons
// in the language of the question. style: MB_YESNO and the like.
int ui_message_box(const std::wstring& text, const std::wstring& title, unsigned style);

}  // namespace androdos
