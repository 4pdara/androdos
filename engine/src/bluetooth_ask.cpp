// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// See bluetooth_ask.h. Drawn by the engine's own process, on top of the app;
// the app is named by what the manager wrote, the device by the name it
// advertises, on one line and without what hides or turns around text.
#include "bluetooth_ask.h"
#include "desktop_text.h"
#include "device_access.h"
#include "ui_language.h"
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace androdos::bluetooth {
namespace {

constexpr const wchar_t* kTitle = L"AndroDos";
constexpr int kMostRefusals = 2;
constexpr WORD kCodeField = 100;

BOOL CALLBACK close_window(HWND window, LPARAM) {
    PostMessageW(window, WM_CLOSE, 0, 0);
    return TRUE;
}

// Closes this thread's boxes once stop is requested or over is set, also one
// that is only about to open.
class Closer {
public:
    Closer(std::stop_token stop, const std::atomic<bool>* over)
        : thread_([thread = GetCurrentThreadId(), stop = std::move(stop), over](std::stop_token end) {
              while (!end.stop_requested()) {
                  if (stop.stop_requested() || (over && *over)) EnumThreadWindows(thread, close_window, 0);
                  Sleep(50);
              }
          }) {}

private:
    std::jthread thread_;
};

std::wstring quoted(const std::wstring& device) {
    const std::wstring name = shown_name(device);
    return name.empty() ? ui_text(ui_language(), L"\u05DE\u05DB\u05E9\u05D9\u05E8 \u05DC\u05DC\u05D0 \u05E9\u05DD", L"a device without a name", L"un appareil sans nom") : name;
}

// A dialog with a line of text, a field and two buttons, made in memory.
class Template {
public:
    void number(DWORD value) { word(LOWORD(value)); word(HIWORD(value)); }
    void word(WORD value) { words_.push_back(value); }
    void text(const std::wstring& value) {
        for (const wchar_t c : value) word(static_cast<WORD>(c));
        word(0);
    }
    void item(DWORD style, DWORD extended, short x, short y, short width, short height, WORD id, WORD kind, const std::wstring& value) {
        if (words_.size() % 2) word(0);  // each starts on four bytes
        number(style | WS_CHILD | WS_VISIBLE);
        number(extended);
        for (const short v : {x, y, width, height}) word(static_cast<WORD>(v));
        word(id);
        word(0xFFFF);
        word(kind);
        text(value);
        word(0);
    }
    const DLGTEMPLATE* get() const { return reinterpret_cast<const DLGTEMPLATE*>(words_.data()); }

private:
    std::vector<WORD> words_;
};

INT_PTR CALLBACK code_dialog(HWND box, UINT message, WPARAM word, LPARAM parameter) {
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrW(box, DWLP_USER, parameter);
        SendDlgItemMessageW(box, kCodeField, EM_LIMITTEXT, 16, 0);
        SetForegroundWindow(box);
        return TRUE;
    }
    if (message == WM_CLOSE) return EndDialog(box, IDCANCEL);
    if (message != WM_COMMAND || (LOWORD(word) != IDOK && LOWORD(word) != IDCANCEL)) return FALSE;
    if (LOWORD(word) == IDOK) {
        wchar_t typed[17]{};
        const UINT size = GetDlgItemTextW(box, kCodeField, typed, 17);
        *reinterpret_cast<std::wstring*>(GetWindowLongPtrW(box, DWLP_USER)) = std::wstring(typed, size);
    }
    return EndDialog(box, LOWORD(word));
}

}  // namespace

bool Questions::ask(std::stop_token stop, const std::wstring& text, int& refusals) {
    if (refusals >= kMostRefusals || stop.stop_requested()) return false;
    const Closer closer(stop, nullptr);
    const bool yes = ask_user(text, kTitle) == IDYES;
    refusals = yes ? 0 : refusals + 1;
    return yes;
}

bool Questions::pairing(std::stop_token stop, const std::wstring& device) {
    const UiLanguage language = ui_language();
    return ask(std::move(stop), ui_text(language, L"\u05D4\u05D0\u05E4\u05DC\u05D9\u05E7\u05E6\u05D9\u05D4 \u05DE\u05D1\u05E7\u05E9\u05EA \u05DC\u05E6\u05DE\u05D3 \u05D0\u05EA \u05D4\u05DE\u05D7\u05E9\u05D1 \u05DC\u05DE\u05DB\u05E9\u05D9\u05E8 Bluetooth:\n\n", L"This app asks to pair this PC with a Bluetooth device:\n\n",
                   L"Cette application demande \u00E0 associer ce PC \u00E0 un appareil Bluetooth\u00A0:\n\n") + app_name(home_) +
                   ui_text(language, L"\n\n\u05D4\u05DE\u05DB\u05E9\u05D9\u05E8: ", L"\n\nThe device: ", L"\n\nL\u2019appareil\u00A0: ") + quoted(device) +
                   ui_text(language, L"\n\n\u05DC\u05E6\u05DE\u05D3? \u05D4\u05E6\u05D9\u05DE\u05D5\u05D3 \u05E0\u05E9\u05DE\u05E8 \u05D1\u2011Windows, \u05D5\u05D0\u05E4\u05E9\u05E8 \u05DC\u05D1\u05D8\u05DC \u05D0\u05D5\u05EA\u05D5 \u05D1\u05D4\u05D2\u05D3\u05E8\u05D5\u05EA \u05D4\u2011Bluetooth \u05E9\u05DC Windows.",
                       L"\n\nPair with it? Windows keeps the pairing, and you can remove it in Windows' Bluetooth settings.",
                       L"\n\nL\u2019associer\u00A0? Windows conserve l\u2019association, et vous pouvez la supprimer dans les param\u00E8tres Bluetooth de Windows."), pairing_refused_);
}

bool Questions::turning_on(std::stop_token stop) {
    const UiLanguage language = ui_language();
    return ask(std::move(stop), ui_text(language, L"\u05D4\u05D0\u05E4\u05DC\u05D9\u05E7\u05E6\u05D9\u05D4 \u05DE\u05D1\u05E7\u05E9\u05EA \u05DC\u05D4\u05E4\u05E2\u05D9\u05DC \u05D0\u05EA \u05D4\u2011Bluetooth \u05E9\u05DC \u05D4\u05DE\u05D7\u05E9\u05D1:\n\n", L"This app asks to turn on this PC's Bluetooth:\n\n",
                   L"Cette application demande \u00E0 activer le Bluetooth de ce PC\u00A0:\n\n") + app_name(home_) +
                   ui_text(language, L"\n\n\u05DC\u05D4\u05E4\u05E2\u05D9\u05DC? \u05D4\u2011Bluetooth \u05D9\u05D5\u05E4\u05E2\u05DC \u05D1\u05DB\u05DC Windows, \u05DC\u05D0 \u05E8\u05E7 \u05D1\u05D0\u05E4\u05DC\u05D9\u05E7\u05E6\u05D9\u05D4.", L"\n\nTurn it on? Bluetooth turns on for all of Windows, not only for the app.",
                       L"\n\nL\u2019activer\u00A0? Le Bluetooth sera activ\u00E9 pour tout Windows, pas seulement pour l\u2019application."), turning_on_refused_);
}

bool Questions::same_code(std::stop_token stop, const std::atomic<bool>& over, const std::wstring& device, const std::wstring& code) {
    const Closer closer(std::move(stop), &over);
    const UiLanguage language = ui_language();
    return ask_user(ui_text(language, L"\u05D4\u05D0\u05DD \u05D4\u05E7\u05D5\u05D3 \u05D4\u05D6\u05D4 \u05DE\u05D5\u05E4\u05D9\u05E2 \u05D2\u05DD \u05D1\u05DE\u05DB\u05E9\u05D9\u05E8?\n\n", L"Does the device show this code too?\n\n", L"L\u2019appareil affiche-t-il aussi ce code\u00A0?\n\n") +
                        quoted(device) + L"\n\n" + shown_name(code), kTitle) == IDYES;
}

void Questions::show_code(std::stop_token stop, const std::atomic<bool>& over, const std::wstring& device, const std::wstring& code) {
    const Closer closer(std::move(stop), &over);
    const UiLanguage language = ui_language();
    ui_message_box(ui_text(language, L"\u05D9\u05E9 \u05DC\u05D4\u05E7\u05DC\u05D9\u05D3 \u05D0\u05EA \u05D4\u05E7\u05D5\u05D3 \u05D4\u05D6\u05D4 \u05D1\u05DE\u05DB\u05E9\u05D9\u05E8:\n\n", L"Type this code on the device:\n\n", L"Saisissez ce code sur l\u2019appareil\u00A0:\n\n") + quoted(device) + L"\n\n" +
                       shown_name(code), kTitle, MB_OK | MB_ICONINFORMATION);
}

std::optional<std::wstring> Questions::code(std::stop_token stop, const std::atomic<bool>& over, const std::wstring& device) {
    const Closer closer(std::move(stop), &over);
    const UiLanguage language = ui_language();
    const bool rtl = language == UiLanguage::Hebrew;
    Template dialog;
    dialog.number(WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE | DS_MODALFRAME | DS_CENTER | DS_SETFONT | DS_SETFOREGROUND);
    dialog.number(WS_EX_TOPMOST | (rtl ? WS_EX_LAYOUTRTL : 0));
    dialog.word(4);  // items
    for (const int v : {0, 0, 240, 92}) dialog.word(static_cast<WORD>(v));
    dialog.word(0);  // no menu, the usual window class
    dialog.word(0);
    dialog.text(kTitle);
    dialog.word(9);
    dialog.text(L"Segoe UI");
    // The text comes just before the field, so a screen reader reads it as the field's name.
    dialog.item(SS_LEFT | SS_NOPREFIX, 0, 10, 10, 220, 28, 0xFFFF, 0x0082,
                ui_text(language, L"\u05D4\u05E7\u05D5\u05D3 \u05DC\u05E6\u05D9\u05DE\u05D5\u05D3, \u05DB\u05E4\u05D9 \u05E9\u05D4\u05D5\u05D0 \u05DE\u05D5\u05E4\u05D9\u05E2 \u05D1\u05DE\u05DB\u05E9\u05D9\u05E8 \u05D0\u05D5 \u05D1\u05D4\u05D5\u05E8\u05D0\u05D5\u05EA \u05E9\u05DC\u05D5: ", L"The pairing code, as the device or its manual shows it: ",
                    L"Le code d\u2019association, tel que l\u2019appareil ou sa notice l\u2019indique\u00A0: ") + quoted(device));
    dialog.item(WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, 0, 10, 42, 220, 14, kCodeField, 0x0081, L"");
    dialog.item(WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 122, 68, 52, 15, IDOK, 0x0080, ui_text(language, L"\u05E6\u05D9\u05DE\u05D5\u05D3", L"Pair", L"Associer"));
    dialog.item(WS_TABSTOP | BS_PUSHBUTTON, 0, 178, 68, 52, 15, IDCANCEL, 0x0080, ui_text(language, L"\u05D1\u05D9\u05D8\u05D5\u05DC", L"Cancel", L"Annuler"));
    std::wstring typed;
    const INT_PTR answer = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), dialog.get(), nullptr, code_dialog, reinterpret_cast<LPARAM>(&typed));
    if (answer != IDOK || typed.empty()) return std::nullopt;
    return typed;
}

}  // namespace androdos::bluetooth
