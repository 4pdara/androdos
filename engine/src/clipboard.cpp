// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Plain text between an app's clipboard and Windows' (ACTIVITY-HOST.md, "The
// clipboard"). The engine reads and writes it, not the app's process: here the
// rules hold whatever the app does. The app sends one message, gets one:
//   set 0|1\n<text>  -> ok | background | large | failed   (1: sensitive)
//   keep             -> ok           (the app's new clip has no text for Windows)
//   clear            -> ok
//   get              -> same | none | background | large | text 0|1\n<text>
//   has              -> same | none | background | text 0|1
// "same": nothing was copied in Windows since the app's own clip. Windows'
// clipboard is read only while the app's window is in front, as Android 10
// allows only the app with the focus; written then too, or to replace what
// this app put there. Text the app marks as sensitive (EXTRA_IS_SENSITIVE)
// carries the formats that keep it out of clipboard monitors, the history and
// the cloud, and text with such a format reaches the app marked as sensitive.
// Nothing of the text is ever logged.
#include "clipboard.h"
#include "clipboard_text.h"
#include <cstring>

namespace androdos {
namespace {

constexpr size_t kLongestText = 1000000;  // UTF-16 units; a phone's limit is about as much

const wchar_t* const kNoMonitors = L"ExcludeClipboardContentFromMonitorProcessing";
const wchar_t* const kHistory = L"CanIncludeInClipboardHistory";
const wchar_t* const kCloud = L"CanUploadToCloudClipboard";

// Another program may hold the clipboard for a moment.
class OpenedClipboard {
public:
    explicit OpenedClipboard(HWND owner) {
        for (int attempt = 0; attempt < 10 && !(open_ = OpenClipboard(owner) != FALSE); ++attempt) Sleep(20);
    }
    ~OpenedClipboard() { if (open_) CloseClipboard(); }
    OpenedClipboard(const OpenedClipboard&) = delete;
    OpenedClipboard& operator=(const OpenedClipboard&) = delete;
    explicit operator bool() const { return open_; }

private:
    bool open_ = false;
};

bool put(UINT format, const void* bytes, size_t size) {
    const HGLOBAL memory = format ? GlobalAlloc(GMEM_MOVEABLE, size) : nullptr;
    void* const target = memory ? GlobalLock(memory) : nullptr;
    if (target) {
        std::memcpy(target, bytes, size);
        GlobalUnlock(memory);
        if (SetClipboardData(format, memory)) return true;  // the clipboard's now
    }
    if (memory) GlobalFree(memory);
    return false;
}

// Whether what is on the clipboard (open) is kept from monitors, history or cloud.
bool kept_private() {
    if (IsClipboardFormatAvailable(RegisterClipboardFormatW(kNoMonitors))) return true;
    for (const wchar_t* name : {kHistory, kCloud}) {
        const UINT format = RegisterClipboardFormatW(name);
        const HANDLE memory = IsClipboardFormatAvailable(format) ? GetClipboardData(format) : nullptr;
        const void* const value = memory && GlobalSize(memory) >= sizeof(DWORD) ? GlobalLock(memory) : nullptr;
        if (!value) continue;
        DWORD allowed = 0;
        std::memcpy(&allowed, value, sizeof(allowed));
        GlobalUnlock(memory);
        if (!allowed) return true;
    }
    return false;
}

std::wstring wide(const std::string& text) {
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(size > 0 ? static_cast<size_t>(size) : 0, L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

std::string narrow(const std::wstring& text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size > 0 ? static_cast<size_t>(size) : 0, '\0');
    if (size > 0) WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}

}  // namespace

ClipboardBroker::ClipboardBroker(DWORD app)
    // Any state now is older than the app's first clip, but not its own: 0 is
    // never a sequence number the app may read.
    : app_(app), known_(0), channel_(kLongestText * 3 + 16, [this](const std::string& message) { return answer(message); }) {}

bool ClipboardBroker::in_front() const {
    DWORD owner = 0;
    const HWND front = GetForegroundWindow();
    return front && GetWindowThreadProcessId(front, &owner) && owner == app_;
}

std::string ClipboardBroker::answer(const std::string& message) {
    if (message.compare(0, 6, "set 0\n") == 0 || message.compare(0, 6, "set 1\n") == 0) return set(message.substr(6), message[4] == '1');
    if (message == "get" || message == "has") return get(message == "get");
    if (message == "clear") return clear();
    if (message != "keep") return "failed";
    known_ = GetClipboardSequenceNumber();
    ours_ = false;
    return "ok";
}

std::string ClipboardBroker::set(const std::string& text, bool sensitive) {
    // Whatever comes of it, the app's own clip is the newest thing copied.
    const DWORD before = GetClipboardSequenceNumber();
    const bool allowed = in_front() || (ours_ && before == known_);
    known_ = before;
    ours_ = false;
    if (!allowed) return "background";
    const std::wstring given = to_windows_lines(wide(text));
    if (given.empty()) return "failed";
    if (given.size() > kLongestText) return "large";
    // The owner of what is set must be a window; it goes again at once, so that
    // no other program ever waits for this thread, and the text stays.
    const HWND owner = CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!owner) return "failed";
    bool done = false;
    {
        const OpenedClipboard clipboard(owner);
        if (clipboard && EmptyClipboard()) {
            // First the marks: with one missing the text is not set.
            const DWORD no = 0;
            done = !sensitive || (put(RegisterClipboardFormatW(kNoMonitors), &no, sizeof(no)) && put(RegisterClipboardFormatW(kHistory), &no, sizeof(no)) &&
                                  put(RegisterClipboardFormatW(kCloud), &no, sizeof(no)));
            done = done && put(CF_UNICODETEXT, given.c_str(), (given.size() + 1) * sizeof(wchar_t));
        }
    }
    DestroyWindow(owner);
    known_ = GetClipboardSequenceNumber();
    ours_ = done;
    return done ? "ok" : "failed";
}

std::string ClipboardBroker::clear() {
    if (ours_ && GetClipboardSequenceNumber() == known_) {
        const OpenedClipboard clipboard(nullptr);
        if (clipboard && GetClipboardSequenceNumber() == known_) EmptyClipboard();
    }
    known_ = GetClipboardSequenceNumber();
    ours_ = false;
    return "ok";
}

std::string ClipboardBroker::get(bool contents) {
    if (known_ && GetClipboardSequenceNumber() == known_) return "same";
    if (!in_front()) return "background";
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return "none";
    const OpenedClipboard clipboard(nullptr);
    if (!clipboard) return "none";
    const std::string head = kept_private() ? "text 1" : "text 0";
    if (!contents) return head;
    const HANDLE memory = GetClipboardData(CF_UNICODETEXT);
    const auto* const characters = memory ? static_cast<const wchar_t*>(GlobalLock(memory)) : nullptr;
    if (!characters) return "none";
    const size_t length = wcsnlen(characters, GlobalSize(memory) / sizeof(wchar_t));
    const std::string text = length > kLongestText ? std::string() : narrow(from_windows_lines(std::wstring(characters, length)));
    GlobalUnlock(memory);
    return length > kLongestText ? "large" : text.empty() ? "none" : head + "\n" + text;
}

}  // namespace androdos
