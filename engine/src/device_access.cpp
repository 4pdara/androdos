// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The Windows user's decision per app and device (art/framework/DEVICE-ACCESS.md),
// outside the AppContainer: kept in DATA_ROOT\APP_ID\device-access.txt, which the
// app cannot write, asked for once in a message box the app can neither draw,
// press nor repeat at will, and changed by the manager in the same file
// (src/AndroDos.Core/DeviceAccess.cs).
#include "device_access.h"
#include "background.h"
#include "desktop_text.h"
#include "ui_language.h"
#include <iostream>
#include <map>
#include <mutex>
#include <syncstream>
#include <utility>

namespace androdos {
namespace {

constexpr int kMostDismissals = 2;
constexpr UINT_PTR kYesTimer = 0xAD05;
constexpr UINT kYesDelay = 1000;  // ms

// Opened by one writer at a time (this engine or the manager): readers and
// other writers wait for the moment it takes.
HANDLE open_file(const std::filesystem::path& home, bool write) {
    const std::wstring path = (home / L"device-access.txt").wstring();
    for (int attempt = 0;; ++attempt) {
        const HANDLE file = CreateFileW(path.c_str(), write ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ, write ? 0 : FILE_SHARE_READ, nullptr,
                                        write ? OPEN_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE || GetLastError() != ERROR_SHARING_VIOLATION || attempt == 20) return file;
        Sleep(25);
    }
}

bool read_file(HANDLE file, DeviceDecisions& decisions) {
    char buffer[kDeviceFileLimit + 1];
    DWORD count = 0;
    return ReadFile(file, buffer, sizeof(buffer), &count, nullptr) && parse_decisions(std::string(buffer, count), decisions);
}

bool keep(const std::filesystem::path& home, Device device, DeviceDecision decision) {
    const HANDLE file = open_file(home, true);
    if (file == INVALID_HANDLE_VALUE) return false;
    DeviceDecisions decisions{};
    read_file(file, decisions);  // a file that is not as written is replaced
    decisions[static_cast<size_t>(device)] = decision;
    const std::string text = format_decisions(decisions);
    DWORD written = 0;
    const bool kept = SetFilePointer(file, 0, nullptr, FILE_BEGIN) == 0 && WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
        written == text.size() && SetEndOfFile(file);
    CloseHandle(file);
    return kept;
}

void CALLBACK enable_yes(HWND box, UINT, UINT_PTR timer, DWORD) {
    KillTimer(box, timer);
    EnableWindow(GetDlgItem(box, IDYES), TRUE);
}

// The question comes when the app chooses, so for its first second a key or a
// click meant for the app cannot be a Yes.
thread_local bool yes_held = false;
LRESULT CALLBACK hold_yes(int code, WPARAM window, LPARAM parameter) {
    const HWND box = reinterpret_cast<HWND>(window);
    if (code == HCBT_ACTIVATE && !yes_held && GetDlgItem(box, IDYES) && SetTimer(box, kYesTimer, kYesDelay, enable_yes)) {
        yes_held = true;
        EnableWindow(GetDlgItem(box, IDYES), FALSE);
    }
    return CallNextHookEx(nullptr, code, window, parameter);
}

// "The app asks to use this PC's <device>: ... Allow it? ..."
std::wstring question(const std::wstring& app, Device device) {
    const wchar_t* const hebrew[] = {L"\u05D1\u05DE\u05D9\u05E7\u05E8\u05D5\u05E4\u05D5\u05DF", L"\u05D1\u05DE\u05D9\u05E7\u05D5\u05DD", L"\u05D1\u05DE\u05E6\u05DC\u05DE\u05D4", L"\u05D1\u2011Bluetooth"};
    const wchar_t* const english[] = {L"microphone", L"location", L"camera", L"Bluetooth"};
    const wchar_t* const french[] = {L"le micro", L"la position", L"la cam\u00E9ra", L"le Bluetooth"};
    const size_t i = static_cast<size_t>(device);
    switch (ui_language()) {
    case UiLanguage::Hebrew:
        return L"\u05D4\u05D0\u05E4\u05DC\u05D9\u05E7\u05E6\u05D9\u05D4 \u05DE\u05D1\u05E7\u05E9\u05EA \u05DC\u05D4\u05E9\u05EA\u05DE\u05E9 " + std::wstring(hebrew[i]) +
            L" \u05E9\u05DC \u05D4\u05DE\u05D7\u05E9\u05D1:\n\n" + app +
            L"\n\n\u05DC\u05D0\u05E4\u05E9\u05E8? \u05D4\u05EA\u05E9\u05D5\u05D1\u05D4 \u05E0\u05E9\u05DE\u05E8\u05EA, \u05D5\u05D0\u05E4\u05E9\u05E8 \u05DC\u05E9\u05E0\u05D5\u05EA \u05D0\u05D5\u05EA\u05D4 "
            L"\u05D1\u2011AndroDos, \u05D1\u05E4\u05E8\u05D8\u05D9 \u05D4\u05D0\u05E4\u05DC\u05D9\u05E7\u05E6\u05D9\u05D4. \u05D1\u05D9\u05D8\u05D5\u05DC: \u05DC\u05D0 \u05E2\u05DB\u05E9\u05D9\u05D5.";
    case UiLanguage::French:
        return L"Cette application demande \u00E0 utiliser " + std::wstring(french[i]) + L" de ce PC\u00A0:\n\n" + app +
            L"\n\nL\u2019autoriser\u00A0? Oui et Non sont conserv\u00E9s, et vous pouvez changer d\u2019avis dans AndroDos, "
            L"dans les d\u00E9tails de l\u2019application. Annuler\u00A0: pas maintenant.";
    default:
        return L"This app asks to use this PC's " + std::wstring(english[i]) + L":\n\n" + app +
            L"\n\nAllow it? Yes and No are kept, and you can change them in AndroDos, in the app's details. Cancel: not now.";
    }
}

}  // namespace

std::wstring app_name(const std::filesystem::path& home) {
    char buffer[1024];
    DWORD count = 0;
    const HANDLE file = CreateFileW((home / L"app-name.txt").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        if (!ReadFile(file, buffer, sizeof(buffer), &count, nullptr)) count = 0;
        CloseHandle(file);
    }
    wchar_t text[sizeof(buffer)];
    const int size = count ? MultiByteToWideChar(CP_UTF8, 0, buffer, static_cast<int>(count), text, static_cast<int>(sizeof(buffer))) : 0;
    const std::wstring whole(text, static_cast<size_t>(size > 0 ? size : 0));
    const size_t end = whole.find(L'\n');
    const std::wstring name = shown_name(whole.substr(0, end));
    const std::wstring package = end == std::wstring::npos ? std::wstring() : shown_name(whole.substr(end + 1, whole.find(L'\n', end + 1) - end - 1));
    if (package.empty()) return L"\u202A" + shown_name(home.filename().wstring()) + L"\u202C";
    return (name.empty() || name == package ? std::wstring() : name + L"\n") + L"\u202A" + package + L"\u202C";  // left to right
}

int ask_user(const std::wstring& text, const std::wstring& title) {
    yes_held = false;
    const HHOOK hook = SetWindowsHookExW(WH_CBT, hold_yes, nullptr, GetCurrentThreadId());
    const int answer = ui_message_box(text, title, MB_YESNOCANCEL | MB_DEFBUTTON2 | MB_ICONQUESTION);
    if (hook) UnhookWindowsHookEx(hook);
    return answer;
}

bool device_usable(const std::filesystem::path& home, Device device, bool in_use) {
    return (!in_background() || (in_use && device != Device::Camera)) && device_allowed(home, device);
}

DeviceDecision device_decision(const std::filesystem::path& home, Device device) {
    const HANDLE file = open_file(home, false);
    if (file == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND ? DeviceDecision::Unasked : DeviceDecision::Denied;
    DeviceDecisions decisions{};
    read_file(file, decisions);
    CloseHandle(file);
    return decisions[static_cast<size_t>(device)];
}

DeviceDecision ask_device(const std::filesystem::path& home, Device device, const std::wstring& title) {
    static std::mutex one;
    static std::map<std::pair<std::wstring, Device>, int> dismissed;  // in this run
    const std::lock_guard<std::mutex> turn(one);
    const DeviceDecision before = device_decision(home, device);
    if (before != DeviceDecision::Unasked) return before;
    int& dismissals = dismissed[{home.wstring(), device}];
    const char* result = "limited";
    DeviceDecision decision = DeviceDecision::Denied;
    if (dismissals < kMostDismissals) {
        const int answer = ask_user(question(app_name(home), device), title);
        if (answer == IDYES || answer == IDNO) {
            const DeviceDecision chosen = answer == IDYES ? DeviceDecision::Allowed : DeviceDecision::Denied;
            const bool kept = keep(home, device, chosen);
            if (kept) decision = chosen;
            result = !kept ? "not-kept" : answer == IDYES ? "allowed" : "denied";
        } else {
            ++dismissals;
            result = "dismissed";
        }
    }
    std::osyncstream(std::cerr) << "ANDRODOS_DEVICE_ACCESS device=" << device_name(device) << " question=" << result << "\n";
    return decision;
}

}  // namespace androdos
