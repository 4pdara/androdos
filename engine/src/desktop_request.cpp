// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What an app asks of the Windows user's desktop (art/framework/ACTIVITY-HOST.md,
// "The Windows user's desktop"), outside the AppContainer.
//
// The app writes one line and reads one line, in turn:
//   link <url>          -> opened | declined | failed
//   save <name>         -> chosen <n> <name> | cancelled | failed
//   open <n> r|w|rw [t] -> handle <value> | failed
//   device <name> check -> allowed | denied | unasked | failed
//   device <name> ask   -> allowed | denied | failed   (device_access.cpp)
//   notifications open <target SDK> -> handles <requests> <answers> <events> | failed
//   notifications ask   -> allowed | denied | unasked  (notifications.cpp)
//   clipboard open      -> handles <requests> <answers> | failed  (clipboard.cpp)
// Every byte of a request comes from the app and is not trusted: a line is
// UTF-8 of at most 8 KiB, a link must pass web_link and the user must confirm
// the address it shows, a name is only a suggestion (suggested_name) for
// Windows' own Save dialog. The app never names a folder or a file of the
// user: it gets a handle to the file the user chose, with no more access than
// reading and writing its contents, and refers to it by number. What it saves
// carries the mark of a file from the internet, as a browser's downloads do.
#include "desktop_request.h"
#include "desktop_text.h"
#include "device_access.h"
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <syncstream>

namespace androdos {
namespace {

constexpr size_t kLongestLine = 8192;
constexpr size_t kMostFiles = 200;  // the last ones

std::string to_utf8(const std::wstring& text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size > 0 ? static_cast<size_t>(size) : 0, '\0');
    if (size > 0) WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring from_utf8(const std::string& text) {
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(size > 0 ? static_cast<size_t>(size) : 0, L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

BOOL CALLBACK close_window(HWND window, LPARAM) {
    PostMessageW(window, WM_CLOSE, 0, 0);
    return TRUE;
}

bool hebrew() { return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_HEBREW; }

// AndroDos and, when it is in front, the title of the app's window (its name).
std::wstring app_title(DWORD app) {
    wchar_t title[64]{};
    DWORD owner = 0;
    const HWND front = GetForegroundWindow();
    if (front && GetWindowThreadProcessId(front, &owner) && owner == app) GetWindowTextW(front, title, 64);
    return title[0] ? L"AndroDos \u2013 " + std::wstring(title) : std::wstring(L"AndroDos");
}

// The mark Windows and its programs know a file from the internet by. Only
// NTFS keeps it; the save goes on without it elsewhere.
void mark_downloaded(const std::wstring& path) {
    HANDLE stream = CreateFileW((path + L":Zone.Identifier").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (stream == INVALID_HANDLE_VALUE) return;
    constexpr char text[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
    DWORD written = 0;
    WriteFile(stream, text, sizeof(text) - 1, &written, nullptr);
    CloseHandle(stream);
}

}  // namespace

DesktopRequests::DesktopRequests(std::filesystem::path home) : home_(std::move(home)) {
    recall();
    HANDLE their_requests = nullptr, their_answers = nullptr;
    const bool made = CreatePipe(&requests_, &their_requests, nullptr, 0) && CreatePipe(&their_answers, &answers_, nullptr, 0) &&
        DuplicateHandle(GetCurrentProcess(), their_requests, GetCurrentProcess(), &child_requests_, 0, TRUE, DUPLICATE_SAME_ACCESS) &&
        DuplicateHandle(GetCurrentProcess(), their_answers, GetCurrentProcess(), &child_answers_, 0, TRUE, DUPLICATE_SAME_ACCESS);
    const DWORD error = GetLastError();
    for (HANDLE h : {their_requests, their_answers})
        if (h) CloseHandle(h);
    if (made) return;
    for (HANDLE h : {requests_, answers_, child_requests_, child_answers_})
        if (h) CloseHandle(h);
    throw std::runtime_error("Desktop request pipes: " + std::to_string(error));
}

DesktopRequests::~DesktopRequests() {
    finish();
    if (thread_.joinable()) return;  // a thread that would not stop still uses the handles
    // One that did not stop goes on with what it uses until this process ends.
    if (notifications_ && !notifications_->finish()) static_cast<void>(notifications_.release());
    if (clipboard_ && !clipboard_->finish()) static_cast<void>(clipboard_.release());
    for (HANDLE h : {requests_, answers_, child_requests_, child_answers_, app_})
        if (h) CloseHandle(h);
    for (const auto& file : files_)
        if (file.second.handle) CloseHandle(file.second.handle);
}

std::vector<std::wstring> DesktopRequests::environment() const {
    return {L"ANDRODOS_DESKTOP=" + std::to_wstring(reinterpret_cast<uintptr_t>(child_requests_)) + L"," +
            std::to_wstring(reinterpret_cast<uintptr_t>(child_answers_)) + L"," + std::to_wstring(GetCurrentProcessId())};
}

void DesktopRequests::start(HANDLE process) {
    CloseHandle(child_requests_);
    CloseHandle(child_answers_);
    child_requests_ = child_answers_ = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), process, GetCurrentProcess(), &app_, PROCESS_DUP_HANDLE, FALSE, 0))
        throw std::runtime_error("Desktop requests: the app process");
    app_process_ = GetProcessId(process);
    thread_ = std::thread([this] { serve(); });
}

void DesktopRequests::finish() {
    if (finished_.exchange(true) || !thread_.joinable()) return;
    // The app is gone, so the read ends by itself; a dialog still open is
    // closed (Cancel).
    const HANDLE thread = reinterpret_cast<HANDLE>(thread_.native_handle());
    for (int attempt = 0; attempt < 100 && WaitForSingleObject(thread, 50) == WAIT_TIMEOUT; ++attempt) {
        if (const DWORD id = thread_id_.load()) EnumThreadWindows(id, close_window, 0);
        CancelSynchronousIo(thread);
    }
    if (WaitForSingleObject(thread, 0) == WAIT_OBJECT_0) thread_.join();
    else std::osyncstream(std::cerr) << "ANDRODOS_DESKTOP stop=late\n";
}

void DesktopRequests::serve() {
    thread_id_ = GetCurrentThreadId();
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::string line;
    char buffer[512];
    DWORD count = 0;
    while (!finished_ && ReadFile(requests_, buffer, sizeof(buffer), &count, nullptr) && count) {
        bool stop = false;
        for (DWORD i = 0; i < count && !stop; ++i) {
            if (buffer[i] != '\n') {
                line += buffer[i];
                stop = line.size() > kLongestLine;
                continue;
            }
            const std::string reply = answer(line) + "\n";
            line.clear();
            DWORD written = 0;
            stop = !WriteFile(answers_, reply.data(), static_cast<DWORD>(reply.size()), &written, nullptr) || written != reply.size();
        }
        if (stop) break;
    }
    if (SUCCEEDED(com)) CoUninitialize();
}

std::string DesktopRequests::answer(const std::string& line) {
    const size_t space = line.find(' ');
    const std::string verb = line.substr(0, space), rest = space == std::string::npos ? std::string() : line.substr(space + 1);
    if (verb == "notifications") return notifications(rest);
    if (verb == "clipboard") return clipboard(rest);
    if (verb == "device") return device(rest);  // apps check often: only the question is logged, by ask_device
    const std::string reply = verb == "link" ? link(rest) : verb == "save" ? save(rest) : verb == "open" ? open(rest) : "failed";
    // Never the address or the name: they can be personal.
    std::osyncstream(std::cerr) << "ANDRODOS_DESKTOP request=" << (verb == "link" || verb == "save" || verb == "open" ? verb : "unknown")
              << " answer=" << reply.substr(0, reply.find(' ')) << "\n";
    return reply;
}

std::string DesktopRequests::device(const std::string& arguments) {
    const size_t space = arguments.find(' ');
    Device which{};
    if (space == std::string::npos || !device_from_name(arguments.substr(0, space), which)) return "failed";
    const std::string what = arguments.substr(space + 1);
    if (what != "check" && what != "ask") return "failed";
    const DeviceDecision decision = what == "ask" ? ask_device(home_, which, app_title(app_process_)) : device_decision(home_, which);
    return decision == DeviceDecision::Allowed ? "allowed" : decision == DeviceDecision::Denied ? "denied" : "unasked";
}

std::string DesktopRequests::notifications(const std::string& arguments) {
    if (!notifications_) notifications_ = std::make_unique<NotificationBroker>(home_, app_process_);
    if (arguments == "ask") return notifications_->ask(app_title(app_process_));
    if (arguments.compare(0, 5, "open ") != 0 || arguments.size() < 6 || arguments.size() > 10 || arguments.find_first_not_of("0123456789", 5) != std::string::npos)
        return "failed";
    return notifications_->open(app_, std::stoi(arguments.substr(5)));
}

std::string DesktopRequests::clipboard(const std::string& arguments) {
    if (arguments != "open") return "failed";
    if (!clipboard_) clipboard_ = std::make_unique<ClipboardBroker>(app_process_);
    return clipboard_->open(app_);
}

std::string DesktopRequests::link(const std::string& url) {
    if (!web_link(url)) return "failed";
    const std::wstring address(url.begin(), url.end());  // printable ASCII
    const std::wstring shown = address.size() > 300 ? address.substr(0, 300) + L"\u2026" : address;
    // The address on a line of its own, left to right.
    const std::wstring text = hebrew()
        ? L"\u05D4\u05D0\u05E4\u05DC\u05D9\u05E7\u05E6\u05D9\u05D4 \u05DE\u05D1\u05E7\u05E9\u05EA \u05DC\u05E4\u05EA\u05D5\u05D7 \u05E7\u05D9\u05E9\u05D5\u05E8 \u05D1\u05D3\u05E4\u05D3\u05E4\u05DF:\n\n\u202A" + shown +
              L"\u202C\n\n\u05DC\u05E4\u05EA\u05D5\u05D7 \u05D0\u05D5\u05EA\u05D5?"
        : L"The app asks to open a link in your browser:\n\n" + shown + L"\n\nOpen it?";
    const UINT direction = hebrew() ? MB_RTLREADING | MB_RIGHT : 0;
    if (MessageBoxW(nullptr, text.c_str(), app_title(app_process_).c_str(),
                    MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND | MB_TOPMOST | direction) != IDYES)
        return "declined";
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", address.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32 ? "opened" : "failed";
}

std::string DesktopRequests::save(const std::string& name) {
    IFileSaveDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return "failed";
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_OVERWRITEPROMPT | FOS_NOREADONLYRETURN | FOS_NOCHANGEDIR |
                       FOS_DONTADDTORECENT);
    dialog->SetFileName(suggested_name(from_utf8(name)).c_str());
    IShellItem* downloads = nullptr;
    if (SUCCEEDED(SHGetKnownFolderItem(FOLDERID_Downloads, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&downloads)))) {
        dialog->SetDefaultFolder(downloads);  // where the user saved last time, when there is such a place
        downloads->Release();
    }
    const HRESULT shown = dialog->Show(nullptr);
    std::wstring path;
    IShellItem* item = nullptr;
    if (SUCCEEDED(shown) && SUCCEEDED(dialog->GetResult(&item))) {
        PWSTR text = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &text))) {
            path = text;
            CoTaskMemFree(text);
        }
        item->Release();
    }
    dialog->Release();
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return "cancelled";
    if (path.empty()) return "failed";
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        std::osyncstream(std::cerr) << "ANDRODOS_DESKTOP save error=" << GetLastError() << "\n";
        return "failed";
    }
    mark_downloaded(path);
    files_[++next_file_] = {path, file};
    while (files_.size() > kMostFiles && files_.begin()->first != next_file_) {
        if (files_.begin()->second.handle) CloseHandle(files_.begin()->second.handle);
        files_.erase(files_.begin());
    }
    remember();
    return "chosen " + std::to_string(next_file_) + " " + to_utf8(path.substr(path.find_last_of(L'\\') + 1));
}

// One line per file: its number, a space and its path (UTF-8).
void DesktopRequests::recall() {
    std::ifstream in(home_ / L"saved-files.txt", std::ios::binary);
    for (std::string line; std::getline(in, line);) {
        const size_t space = line.find(' ');
        if (space == 0 || space == std::string::npos || space > 6 || line.find_first_not_of("0123456789") != space) continue;
        const unsigned number = static_cast<unsigned>(std::stoul(line.substr(0, space)));
        const std::wstring path = from_utf8(line.substr(space + 1));
        if (path.empty()) continue;
        files_[number].path = path;
        next_file_ = std::max(next_file_, number);
    }
}

void DesktopRequests::remember() {
    const std::filesystem::path temporary = home_ / L"saved-files.new", target = home_ / L"saved-files.txt";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        for (const auto& file : files_) out << file.first << ' ' << to_utf8(file.second.path) << '\n';
        if (!out.flush()) return;
    }
    MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING);
}

std::string DesktopRequests::open(const std::string& arguments) {
    unsigned number = 0;
    size_t at = 0;
    for (; at < arguments.size() && at < 6 && arguments[at] >= '0' && arguments[at] <= '9'; ++at)
        number = number * 10 + static_cast<unsigned>(arguments[at] - '0');
    const auto file = files_.find(number);
    if (at == 0 || file == files_.end()) return "failed";
    const std::string mode = arguments.substr(at);
    const bool truncate = mode == " w t" || mode == " rw t";
    const bool read = mode == " r" || mode == " rw" || mode == " rw t", write = truncate || mode == " w" || mode == " rw";
    if (!read && !write) return "failed";
    // The file's contents and nothing else: no deleting, renaming or rights.
    const DWORD access = SYNCHRONIZE | FILE_READ_ATTRIBUTES | (read ? FILE_READ_DATA : 0) | (write ? FILE_WRITE_DATA | FILE_APPEND_DATA : 0);
    if (!file->second.handle) {  // chosen in an earlier run: the same file, if it is still there
        const HANDLE again = CreateFileW(file->second.path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (again == INVALID_HANDLE_VALUE) return "failed";
        file->second.handle = again;
    }
    HANDLE opened = ReOpenFile(file->second.handle, access, FILE_SHARE_READ | FILE_SHARE_WRITE, 0);
    if (opened == INVALID_HANDLE_VALUE) return "failed";
    if (truncate && !SetEndOfFile(opened)) {
        CloseHandle(opened);
        return "failed";
    }
    HANDLE theirs = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), opened, app_, &theirs, 0, FALSE, DUPLICATE_SAME_ACCESS | DUPLICATE_CLOSE_SOURCE)) return "failed";
    return "handle " + std::to_string(reinterpret_cast<uintptr_t>(theirs));
}

}  // namespace androdos
