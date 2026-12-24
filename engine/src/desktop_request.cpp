// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What an app asks of the Windows user's desktop (art/framework/ACTIVITY-HOST.md,
// "The Windows user's desktop"), outside the AppContainer.
//
// The app writes one line and reads one line, in turn:
//   link <url>          -> opened | declined | failed
//   save <name>         -> chosen <n> <name> | cancelled | failed
//   open <n> r|w|rw [t] -> handle <value> | failed
//   keep <file>         -> chosen <n> <name> | ask | failed   (a copy in Downloads\AndroDos\<app>)
//   kept <n>            -> kept <folder> | failed             (it is whole: it gets its name)
//   drop <n>            -> kept | failed                      (it is not: it goes)
//   device <name> check -> allowed | denied | unasked | failed
//   device <name> ask   -> allowed | denied | failed   (device_access.cpp)
//   notifications open <target SDK> -> handles <requests> <answers> <events> | failed
//   notifications ask   -> allowed | denied | unasked  (notifications.cpp)
//   clipboard open      -> handles <requests> <answers> | failed  (clipboard.cpp)
//   media open          -> handles <requests> <answers> <events> | failed  (media_controls.cpp)
//   speech open         -> handles <requests> <answers> | failed  (speech.cpp)
//   background open     -> handles <requests> <answers> <events> | failed  (background.cpp)
//   wifi open           -> handles <requests> <answers> | failed  (wifi.cpp)
//   proxy open          -> handles <requests> <answers> | failed  (proxy.cpp)
//   hello open          -> handles <requests> <answers> <events> | failed  (hello.cpp)
//   install open        -> handles <requests> <answers> <events> | failed  (install.cpp)
//   settings speech     -> opened | declined | failed   (Windows' page for voices)
//   settings wifi       -> opened | declined | failed   (Windows' list of networks; no other page)
// Every byte of a request comes from the app and is not trusted: a line is
// UTF-8 of at most 8 KiB, a link must pass web_link and the user must confirm
// the address it shows, a name is only a suggestion (suggested_name) for
// Windows' own Save dialog. The app never names a folder or a file of the
// user: it gets a handle to the file the user chose, with no more access than
// reading and writing its contents, and refers to it by number. What it saves
// carries the mark of a file from the internet, as a browser's downloads do.
// keep asks nothing: the folder is chosen here, the file never replaces one the
// app did not make in this run and that stayed as it was, and a kind that
// Windows runs, or acts on when its folder is looked at, goes to the Save
// dialog instead (quiet_name).
#include "desktop_request.h"
#include "desktop_text.h"
#include "device_access.h"
#include "ui_language.h"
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
constexpr unsigned kMostKept = 500;  // copies in one run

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

uint64_t last_change(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
    return static_cast<uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32 | data.ftLastWriteTime.dwLowDateTime;
}

std::wstring first_line(const std::filesystem::path& file) {
    std::string line;
    std::ifstream in(file, std::ios::binary);
    std::getline(in, line);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    return line.size() > 1024 ? std::wstring() : from_utf8(line);
}

BOOL CALLBACK close_window(HWND window, LPARAM) {
    PostMessageW(window, WM_CLOSE, 0, 0);
    return TRUE;
}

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
    if (media_ && !media_->finish()) static_cast<void>(media_.release());
    if (speech_ && !speech_->finish()) static_cast<void>(speech_.release());
    if (background_ && !background_->finish()) static_cast<void>(background_.release());
    if (wifi_ && !wifi_->finish()) static_cast<void>(wifi_.release());
    if (proxy_ && !proxy_->finish()) static_cast<void>(proxy_.release());
    if (hello_ && !hello_->finish()) static_cast<void>(hello_.release());
    if (install_ && !install_->finish()) static_cast<void>(install_.release());
    for (HANDLE h : {requests_, answers_, child_requests_, child_answers_, app_})
        if (h) CloseHandle(h);
    while (!files_.empty()) close_file(files_.begin()->first);
}

// Forgets the file; a copy that did not become whole goes.
void DesktopRequests::close_file(unsigned number) {
    const auto file = files_.find(number);
    if (file == files_.end()) return;
    if (file->second.handle) CloseHandle(file->second.handle);
    if (!file->second.source.empty()) DeleteFileW(file->second.path.c_str());
    files_.erase(file);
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
    if (verb == "media") return media(rest);
    if (verb == "speech") return speech(rest);
    if (verb == "wifi") return wifi(rest);
    if (verb == "proxy") return proxy(rest);
    if (verb == "background") return background(rest);
    if (verb == "hello") return hello(rest);
    if (verb == "install") return install(rest);
    if (verb == "device") return device(rest);  // apps check often: only the question is logged, by ask_device
    const std::string reply = verb == "link" ? link(rest) : verb == "save" ? save(rest) : verb == "open" ? open(rest)
        : verb == "keep" ? keep(rest) : verb == "kept" || verb == "drop" ? kept(rest, verb == "kept") : verb == "settings" ? settings(rest) : "failed";
    // Never the address or the name: they can be personal.
    std::osyncstream(std::cerr) << "ANDRODOS_DESKTOP request=" << (verb == "link" || verb == "save" || verb == "open" || verb == "keep" || verb == "kept" || verb == "drop" || verb == "settings" ? verb : "unknown")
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

std::string DesktopRequests::media(const std::string& arguments) {
    if (arguments != "open" || media_) return "failed";
    media_ = std::make_unique<MediaBroker>(home_);
    return media_->open(app_);
}

std::string DesktopRequests::speech(const std::string& arguments) {
    if (arguments != "open") return "failed";
    if (!speech_) speech_ = std::make_unique<SpeechBroker>();
    return speech_->open(app_);
}

std::string DesktopRequests::background(const std::string& arguments) {
    if (arguments != "open" || background_) return "failed";
    background_ = std::make_unique<BackgroundBroker>(home_, app_process_);
    return background_->open(app_);
}

std::string DesktopRequests::wifi(const std::string& arguments) {
    if (arguments != "open") return "failed";
    if (!wifi_) wifi_ = std::make_unique<WifiBroker>(home_, [app = app_process_] { return app_title(app); });
    return wifi_->open(app_);
}

std::string DesktopRequests::proxy(const std::string& arguments) {
    if (arguments != "open" || proxy_) return "failed";
    proxy_ = std::make_unique<ProxyBroker>();
    return proxy_->open(app_, app_process_);
}

std::string DesktopRequests::hello(const std::string& arguments) {
    if (arguments != "open" || hello_) return "failed";
    hello_ = std::make_unique<HelloBroker>(home_, app_process_);
    return hello_->open(app_);
}

std::string DesktopRequests::install(const std::string& arguments) {
    if (arguments != "open" || install_) return "failed";
    install_ = std::make_unique<InstallBroker>(home_);
    return install_->open(app_);
}

// Windows' page where voices are added, or its list of Wi-Fi networks. The user is
// asked, as for a link; the address is one of these two, whatever the app sent.
std::string DesktopRequests::settings(const std::string& page) {
    const bool networks = page == "wifi";
    if (page != "speech" && !networks) return "failed";
    const std::wstring text = networks ? ui_text(ui_language(),
        L"\u05D4\u05D0\u05E4\u05DC\u05D9\u05E7\u05E6\u05D9\u05D4 \u05DE\u05D1\u05E7\u05E9\u05EA \u05DC\u05E4\u05EA\u05D5\u05D7 \u05D0\u05EA \u05E8\u05E9\u05D9\u05DE\u05EA \u05E8\u05E9\u05EA\u05D5\u05EA \u05D4-Wi-Fi \u05E9\u05DC Windows.\n\n\u05DC\u05E4\u05EA\u05D5\u05D7 \u05D0\u05D5\u05EA\u05D4?",
        L"The app asks to open Windows' list of Wi-Fi networks.\n\nOpen it?",
        L"L\u2019application demande \u00E0 ouvrir la liste des r\u00E9seaux Wi-Fi de Windows.\n\nL\u2019ouvrir ?") : ui_text(ui_language(),
        L"\u05D4\u05D0\u05E4\u05DC\u05D9\u05E7\u05E6\u05D9\u05D4 \u05DE\u05D1\u05E7\u05E9\u05EA \u05DC\u05E4\u05EA\u05D5\u05D7 \u05D0\u05EA \u05D4\u05D2\u05D3\u05E8\u05D5\u05EA \u05D4\u05D3\u05D9\u05D1\u05D5\u05E8 \u05E9\u05DC Windows, "
        L"\u05E9\u05D1\u05D4\u05DF \u05DE\u05D5\u05E1\u05D9\u05E4\u05D9\u05DD \u05E7\u05D5\u05DC\u05D5\u05EA.\n\n\u05DC\u05E4\u05EA\u05D5\u05D7 \u05D0\u05D5\u05EA\u05DF?",
        L"The app asks to open Windows' speech settings, where voices are added.\n\nOpen them?",
        L"L\u2019application demande \u00E0 ouvrir les param\u00E8tres vocaux de Windows, o\u00F9 l\u2019on ajoute des voix.\n\nLes ouvrir\u00A0?");
    if (ui_message_box(text, app_title(app_process_), MB_YESNO | MB_ICONQUESTION) != IDYES)
        return "declined";
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", networks ? L"ms-availablenetworks:" : L"ms-settings:speech", nullptr, nullptr, SW_SHOWNORMAL)) > 32 ? "opened" : "failed";
}

std::string DesktopRequests::link(const std::string& url) {
    if (!web_link(url)) return "failed";
    const std::wstring address(url.begin(), url.end());  // printable ASCII
    const std::wstring shown = address.size() > 300 ? address.substr(0, 300) + L"\u2026" : address;
    // The address on a line of its own, left to right.
    const UiLanguage language = ui_language();
    const std::wstring text = ui_text(language,
        L"\u05D4\u05D0\u05E4\u05DC\u05D9\u05E7\u05E6\u05D9\u05D4 \u05DE\u05D1\u05E7\u05E9\u05EA \u05DC\u05E4\u05EA\u05D5\u05D7 \u05E7\u05D9\u05E9\u05D5\u05E8 \u05D1\u05D3\u05E4\u05D3\u05E4\u05DF:\n\n\u202A",
        L"The app asks to open a link in your browser:\n\n",
        L"L\u2019application demande \u00E0 ouvrir un lien dans votre navigateur\u00A0:\n\n") + shown + ui_text(language,
        L"\u202C\n\n\u05DC\u05E4\u05EA\u05D5\u05D7 \u05D0\u05D5\u05EA\u05D5?",
        L"\n\nOpen it?",
        L"\n\nL\u2019ouvrir\u00A0?");
    if (ui_message_box(text, app_title(app_process_), MB_YESNO | MB_ICONQUESTION) != IDYES)
        return "declined";
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", address.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32) return "failed";
    // When, for a link that comes back and that several running apps would take (AppLinks in AndroDos.Core).
    std::ofstream(home_ / L"browser.txt", std::ios::binary | std::ios::trunc) << "opened\n";
    return "opened";
}

std::string DesktopRequests::save(const std::string& name) {
    IFileSaveDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return "failed";
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_OVERWRITEPROMPT | FOS_NOREADONLYRETURN | FOS_NOCHANGEDIR |
                       FOS_DONTADDTORECENT);
    dialog->SetFileName(suggested_name(from_utf8(name)).c_str());
    // The dialog starts in the app's own folder in Downloads.
    const std::filesystem::path own = app_folder();
    IShellItem* folder = nullptr;
    if (!own.empty() && SUCCEEDED(SHCreateItemFromParsingName(own.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
        dialog->SetFolder(folder);
        folder->Release();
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
    if (!own.empty()) {  // made for the dialog and not used: only an empty folder goes
        const auto parent = own.parent_path();
        if (path.compare(0, own.wstring().size(), own.wstring()) != 0 && RemoveDirectoryW(own.c_str())) RemoveDirectoryW(parent.c_str());
    }
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return "cancelled";
    if (path.empty()) return "failed";
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        std::osyncstream(std::cerr) << "ANDRODOS_DESKTOP save error=" << GetLastError() << "\n";
        return "failed";
    }
    mark_downloaded(path);
    files_[++next_file_] = {path, file, {}};
    while (files_.size() > kMostFiles && files_.begin()->first != next_file_) close_file(files_.begin()->first);
    remember();
    return "chosen " + std::to_string(next_file_) + " " + to_utf8(path.substr(path.find_last_of(L'\\') + 1));
}

// Downloads\AndroDos\<the app's name>, made when it is not there; empty when
// that fails. The folder keeps its name when the app's changes, and two apps of
// one name have two folders.
std::filesystem::path DesktopRequests::app_folder() {
    PWSTR text = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_CREATE, nullptr, &text))) return {};
    const std::filesystem::path all = std::filesystem::path(text) / L"AndroDos";
    CoTaskMemFree(text);
    constexpr wchar_t kName[] = L"downloads-folder.txt";
    std::wstring name = first_line(home_ / kName);
    std::error_code error;
    if (name.empty() || suggested_name(name) != name) {
        name = first_line(home_ / L"app-name.txt");
        name = suggested_name(name.empty() ? home_.filename().wstring() : name);
        const auto taken = [&](const std::wstring& candidate) {
            for (std::filesystem::directory_iterator at(home_.parent_path(), error), end; !error && at != end; at.increment(error))
                if (at->path() != home_ && _wcsicmp(first_line(at->path() / kName).c_str(), candidate.c_str()) == 0) return true;
            return false;
        };
        const std::wstring plain = name;
        for (int i = 2; i < 100 && taken(name); ++i) name = plain + L" (" + std::to_wstring(i) + L")";
        std::ofstream(home_ / kName, std::ios::binary | std::ios::trunc) << to_utf8(name) << '\n';
    }
    const std::filesystem::path folder = all / name;
    std::filesystem::create_directories(folder, error);
    return std::filesystem::is_directory(folder, error) ? folder : std::filesystem::path();
}

std::string DesktopRequests::keep(const std::string& inside) {
    const std::wstring name = suggested_name(from_utf8(inside));
    if (!quiet_name(name)) return "ask";
    if (inside.empty() || kept_files_ >= kMostKept) return "failed";
    ++kept_files_;
    const std::filesystem::path folder = app_folder();
    if (folder.empty()) return "failed";
    const std::wstring path = (folder / (L"~" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(next_file_ + 1) + L".androdos-part")).wstring();
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        std::osyncstream(std::cerr) << "ANDRODOS_DESKTOP keep error=" << GetLastError() << "\n";
        return "failed";
    }
    files_[++next_file_] = {path, file, inside};
    return "chosen " + std::to_string(next_file_) + " " + to_utf8(name);
}

std::string DesktopRequests::kept(const std::string& number, bool whole) {
    if (number.empty() || number.size() > 6 || number.find_first_not_of("0123456789") != std::string::npos) return "failed";
    const unsigned id = static_cast<unsigned>(std::stoul(number));
    const auto file = files_.find(id);
    if (file == files_.end()) return "failed";
    const std::string source = file->second.source;
    const std::wstring part = file->second.path;
    if (source.empty()) return whole ? "kept " + to_utf8(std::filesystem::path(part).parent_path().filename().wstring()) : "kept";  // the user chose its place
    if (!whole) {
        close_file(id);
        return "kept";
    }
    mark_downloaded(part);
    CloseHandle(file->second.handle);
    file->second.handle = nullptr;
    const std::filesystem::path folder = std::filesystem::path(part).parent_path(), name = suggested_name(from_utf8(source));
    const auto move = [&](const std::wstring& to, DWORD flags) {
        for (int attempt = 0;; ++attempt) {  // a virus scanner may still hold the file
            if (MoveFileExW(part.c_str(), to.c_str(), flags)) return true;
            const DWORD error = GetLastError();
            if (attempt >= 20 || (error != ERROR_SHARING_VIOLATION && (error != ERROR_ACCESS_DENIED || GetFileAttributesW(to.c_str()) != INVALID_FILE_ATTRIBUTES)))
                return false;
            Sleep(100);
        }
    };
    // The app changed its file: the copy follows, unless the user changed that.
    std::wstring target;
    const auto before = copies_.find(source);
    if (before != copies_.end() && last_change(before->second.first) == before->second.second && move(before->second.first, MOVEFILE_REPLACE_EXISTING))
        target = before->second.first;
    for (int i = 0; i < 10000 && target.empty(); ++i) {
        const std::wstring candidate = (folder / (i == 0 ? name.wstring() : name.stem().wstring() + L" (" + std::to_wstring(i) + L")" + name.extension().wstring())).wstring();
        if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) continue;
        if (move(candidate, 0)) target = candidate;
        else if (GetFileAttributesW(candidate.c_str()) == INVALID_FILE_ATTRIBUTES) break;
    }
    if (target.empty()) {
        std::osyncstream(std::cerr) << "ANDRODOS_DESKTOP kept error=" << GetLastError() << "\n";
        close_file(id);
        return "failed";
    }
    files_.erase(id);
    copies_[source] = {target, last_change(target)};
    return "kept AndroDos\\" + to_utf8(folder.filename().wstring());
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
        for (const auto& file : files_)
            if (file.second.source.empty()) out << file.first << ' ' << to_utf8(file.second.path) << '\n';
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
