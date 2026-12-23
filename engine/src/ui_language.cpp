// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "ui_language.h"
#include <windows.h>

namespace androdos {
namespace {

UiLanguage windows_language() { return ui_language_of(L"", PRIMARYLANGID(GetUserDefaultUILanguage())); }

// Windows writes Yes, No and Cancel in its own language. The question names
// them, so they get the words of its language when that is another one.
LRESULT CALLBACK name_buttons(int code, WPARAM window, LPARAM parameter) {
    const HWND box = reinterpret_cast<HWND>(window);
    if (code == HCBT_ACTIVATE && GetDlgItem(box, IDYES)) {
        const UiLanguage language = ui_language();
        const struct { int id; const wchar_t* text; } buttons[] = {
            {IDYES, ui_text(language, L"&\u05DB\u05DF", L"&Yes", L"&Oui")},
            {IDNO, ui_text(language, L"&\u05DC\u05D0", L"&No", L"&Non")},
            {IDCANCEL, ui_text(language, L"\u05D1\u05D9\u05D8\u05D5\u05DC", L"Cancel", L"Annuler")}};
        for (const auto& button : buttons)
            if (const HWND control = GetDlgItem(box, button.id)) SetWindowTextW(control, button.text);
    }
    return CallNextHookEx(nullptr, code, window, parameter);
}

}  // namespace

UiLanguage ui_language() {
    wchar_t chosen[8]{};
    const DWORD length = GetEnvironmentVariableW(L"ANDRODOS_UI_LANGUAGE", chosen, 8);
    return ui_language_of(length && length < 8 ? std::wstring(chosen, length) : std::wstring(), PRIMARYLANGID(GetUserDefaultUILanguage()));
}

int ui_message_box(const std::wstring& text, const std::wstring& title, unsigned style) {
    const HHOOK hook = ui_language() == windows_language() ? nullptr : SetWindowsHookExW(WH_CBT, name_buttons, nullptr, GetCurrentThreadId());
    const int answer = MessageBoxW(nullptr, text.c_str(), title.c_str(),
                                   style | MB_SETFOREGROUND | MB_TOPMOST | (ui_language() == UiLanguage::Hebrew ? MB_RTLREADING | MB_RIGHT : 0));
    if (hook) UnhookWindowsHookEx(hook);
    return answer;
}

}  // namespace androdos
