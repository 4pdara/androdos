// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// An app in the background and its icon in Windows' notification area
// (BACKGROUND-HOST.md). The app sends one message, gets one:
//   size                                         -> <pixels>
//   identity <name bytes> <size>\n<name><RGBA>   -> ok | failed
//   closing                                      -> background | close
//   returning                                    -> ok | failed   (the user opened it: its window comes)
//   ending                                       -> ok   (its last activity ended)
//   linked                                       -> ok | failed   (the screen for a link starts: its window comes forward)
// and gets events: open, close (by the user), link <address> (from the user's browser).
// The app is not trusted with any of it: whether it may go on is read from the
// user's file, the icon is made here from raw pixels, the name is the one the
// manager wrote, it returns only after its user opened it or clicked one of its
// notifications, and Close ends the process also when the app does not answer.
// It is never hidden without an icon: that goes once its window is there. No
// name is logged.
#include "background.h"
#include "background_text.h"
#include "ui_language.h"
#include <psapi.h>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <algorithm>
#include <charconv>
#include <cstring>
#include <fstream>
#include <iostream>
#include <mutex>
#include <set>
#include <syncstream>
#include <vector>

namespace androdos {
namespace {

constexpr wchar_t kClass[] = L"AndroDosBackground";
constexpr int kLargestIcon = 64;
constexpr UINT kIconMessage = WM_APP + 1, kClosingMessage = WM_APP + 2, kReturningMessage = WM_APP + 3, kEndingMessage = WM_APP + 4,
    kIdentityMessage = WM_APP + 5, kStopMessage = WM_APP + 6, kNoticeMessage = WM_APP + 7, kLinkedMessage = WM_APP + 8;
constexpr UINT_PTR kForceTimer = 1, kIconTimer = 2, kSoonTimer = 3, kLaterTimer = 4, kReturnTimer = 5, kNoticeTimer = 6;
constexpr UINT kForceMs = 10000, kIconMs = 2000, kSoonMs = 5000, kLaterMs = 60000, kReturnMs = 200, kNoticeMs = 500;
constexpr ULONGLONG kUserMs = 10000, kNoWindowMs = 30000;  // after the user opened it; for its window to come
constexpr DWORD kSessionMs = 3000;
// An app without a window: stuck when it also does nothing (less than kIdleMs of processor time in kWatchMs), or after
// kStuckMs whatever it does: a first start may be long, and then it is busy.
constexpr DWORD kWatchMs = 10000, kQuietMs = 60000, kStuckMs = 240000;
constexpr ULONGLONG kWokenMs = 120000;  // for a woken app's code to run: nobody waits for it, and nobody would end it
constexpr ULONGLONG kIdleMs = 500;
constexpr int kMarkTimes = 4;  // a window's button may come a moment after the window, and Windows does not say that it had none
constexpr UINT kOpen = 1, kClose = 2;

std::atomic<bool> hidden_app{false}, unanswered{false}, starts_hidden{false}, broker_runs{false};
std::atomic<DWORD> app_process{0};
std::atomic<ULONGLONG> user_opened{0};  // when the user last opened the app or clicked a notification of it
std::mutex job_lock;
HANDLE app_job = nullptr;

std::mutex notice_lock;
std::set<unsigned> notices;  // the app's notifications that its user has not dealt with
std::atomic<HWND> notice_window{nullptr};  // the broker's, which shows the dot for them

struct Identity { std::wstring text; HICON icon, dotted; };

std::wstring wide(const std::string& text) {
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(size > 0 ? static_cast<size_t>(size) : 0, L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}
std::u16string units(const std::wstring& text) { return std::u16string(text.begin(), text.end()); }
std::wstring event_name(const std::filesystem::path& home, const char16_t* what) {
    const std::u16string name = background_event(units(home.wstring()), what);
    return std::wstring(name.begin(), name.end());
}

struct AppWindow { DWORD app; HWND window; };
BOOL CALLBACK find_window(HWND window, LPARAM parameter) {
    auto& wanted = *reinterpret_cast<AppWindow*>(parameter);
    DWORD owner = 0;
    wchar_t name[32]{};
    if (!IsWindowVisible(window) || !GetWindowThreadProcessId(window, &owner) || owner != wanted.app || !GetClassNameW(window, name, 32) ||
        std::wstring(name) != L"AndroDosWindow")
        return TRUE;
    wanted.window = window;
    return FALSE;
}

// Every window of the app that is there is in the taskbar. Windows says so, not the app.
struct AppWindows { DWORD app; int open, minimized; };
BOOL CALLBACK count_windows(HWND window, LPARAM parameter) {
    auto& counted = *reinterpret_cast<AppWindows*>(parameter);
    AppWindow one{counted.app, nullptr};
    if (find_window(window, reinterpret_cast<LPARAM>(&one))) return TRUE;
    ++(IsIconic(window) ? counted.minimized : counted.open);
    return TRUE;
}
bool minimized_app() {
    AppWindows counted{app_process, 0, 0};
    if (counted.app) EnumWindows(count_windows, reinterpret_cast<LPARAM>(&counted));
    return counted.minimized && !counted.open;
}

// The pixels of a window's icon (the app's, always of 32 bits): red, green, blue and alpha. Empty: it cannot be read.
std::string icon_pixels(HICON icon, int& size) {
    ICONINFO info{};
    if (!GetIconInfo(icon, &info)) return {};
    std::string out;
    BITMAP shape{};
    if (info.hbmColor && GetObjectW(info.hbmColor, sizeof(shape), &shape) && shape.bmWidth == shape.bmHeight && shape.bmWidth >= 8 && shape.bmWidth <= 256) {
        BITMAPINFO header{};
        header.bmiHeader.biSize = sizeof(header.bmiHeader);
        header.bmiHeader.biWidth = shape.bmWidth;
        header.bmiHeader.biHeight = -shape.bmHeight;
        header.bmiHeader.biPlanes = 1;
        header.bmiHeader.biBitCount = 32;
        header.bmiHeader.biCompression = BI_RGB;
        out.resize(static_cast<size_t>(shape.bmWidth) * static_cast<size_t>(shape.bmHeight) * 4);
        const HDC screen = GetDC(nullptr);
        if (!screen || GetDIBits(screen, info.hbmColor, 0, static_cast<UINT>(shape.bmHeight), out.data(), &header, DIB_RGB_COLORS) != shape.bmHeight) out.clear();
        if (screen) ReleaseDC(nullptr, screen);
        for (size_t i = 0; i + 3 < out.size(); i += 4) std::swap(out[i], out[i + 2]);
        size = shape.bmWidth;
    }
    if (info.hbmColor) DeleteObject(info.hbmColor);
    if (info.hbmMask) DeleteObject(info.hbmMask);
    return out;
}
// A window has two, and which one a taskbar button shows depends on Windows and on the size of the buttons.
constexpr WPARAM kIconKinds[] = {ICON_BIG, ICON_SMALL};
// A window of the app may not answer: it is not waited for long.
HICON window_icon(HWND window, WPARAM kind) {
    DWORD_PTR icon = 0;
    return SendMessageTimeoutW(window, WM_GETICON, kind, 0, SMTO_ABORTIFHUNG, 200, &icon) ? reinterpret_cast<HICON>(icon) : nullptr;
}
bool set_window_icon(HWND window, WPARAM kind, HICON icon) {
    DWORD_PTR before = 0;
    return SendMessageTimeoutW(window, WM_SETICON, kind, reinterpret_cast<LPARAM>(icon), SMTO_ABORTIFHUNG, 200, &before) != 0;
}
// The taskbar looks at a window's icon again when its title is set, also to the one that it has.
void look_again(HWND window) {
    wchar_t title[512]{};
    DWORD_PTR answer = 0;
    if (GetWindowTextW(window, title, static_cast<int>(std::size(title))) > 0)
        SendMessageTimeoutW(window, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(title), SMTO_ABORTIFHUNG, 200, &answer);
}

struct TaskbarWindows { DWORD app; std::vector<HWND> windows; };
BOOL CALLBACK list_windows(HWND window, LPARAM parameter) {
    auto& list = *reinterpret_cast<TaskbarWindows*>(parameter);
    AppWindow one{list.app, nullptr};
    if (!find_window(window, reinterpret_cast<LPARAM>(&one))) list.windows.push_back(window);
    return TRUE;
}

HWND shown_window(DWORD app) {
    AppWindow found{app, nullptr};
    EnumWindows(find_window, reinterpret_cast<LPARAM>(&found));
    return found.window;
}

// A 32-bit icon from size x size pixels of red, green, blue and alpha.
HICON make_icon(const std::string& rgba, int size) {
    BITMAPV5HEADER header{};
    header.bV5Size = sizeof(header);
    header.bV5Width = size;
    header.bV5Height = -size;
    header.bV5Planes = 1;
    header.bV5BitCount = 32;
    header.bV5Compression = BI_BITFIELDS;
    header.bV5RedMask = 0x00ff0000;
    header.bV5GreenMask = 0x0000ff00;
    header.bV5BlueMask = 0x000000ff;
    header.bV5AlphaMask = 0xff000000;
    void* bits = nullptr;
    const HDC screen = GetDC(nullptr);
    const HBITMAP color = screen ? CreateDIBSection(screen, reinterpret_cast<BITMAPINFO*>(&header), DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (screen) ReleaseDC(nullptr, screen);
    if (!color || !bits) {
        if (color) DeleteObject(color);
        return nullptr;
    }
    auto* to = static_cast<char*>(bits);
    for (size_t i = 0; i + 3 < rgba.size(); i += 4) {
        to[i] = rgba[i + 2];
        to[i + 1] = rgba[i + 1];
        to[i + 2] = rgba[i];
        to[i + 3] = rgba[i + 3];
    }
    // The AND mask, all zero: the alpha decides (monochrome rows are WORD-aligned).
    const std::vector<BYTE> clear(static_cast<size_t>((size + 15) / 16 * 2) * static_cast<size_t>(size), 0);
    const HBITMAP mask = CreateBitmap(size, size, 1, 1, clear.data());
    ICONINFO info{};
    info.fIcon = TRUE;
    info.hbmColor = color;
    info.hbmMask = mask;
    const HICON icon = mask ? CreateIconIndirect(&info) : nullptr;
    DeleteObject(color);
    if (mask) DeleteObject(mask);
    return icon;
}

struct Used { size_t working_set = 0, commit = 0; };
const wchar_t* notice_words() {
    return ui_text(ui_language(), L"\u05D4\u05EA\u05E8\u05D0\u05D4 \u05D7\u05D3\u05E9\u05D4", L"New notification", L"Nouvelle notification");
}
Used memory_of(HANDLE process) {
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (!process || !K32GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters))) return {};
    return {counters.WorkingSetSize, counters.PrivateUsage};
}
Used memory_of(DWORD id) {
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, id);
    const Used used = memory_of(process);
    if (process) CloseHandle(process);
    return used;
}

}  // namespace

void user_asked_app(DWORD app) {
    user_opened = GetTickCount64();
    AllowSetForegroundWindow(app);
}

namespace {
void notices_changed() {
    if (const HWND window = notice_window) PostMessageW(window, kNoticeMessage, 0, 0);
}
}  // namespace

void notice_shown(unsigned key) {
    {
        const std::lock_guard<std::mutex> hold(notice_lock);
        notices.insert(key);
    }
    notices_changed();
}
void notice_gone(unsigned key) {
    {
        const std::lock_guard<std::mutex> hold(notice_lock);
        if (!notices.erase(key)) return;
    }
    notices_changed();
}

bool bring_app_forward(DWORD app) {
    user_asked_app(app);
    {
        const std::lock_guard<std::mutex> hold(notice_lock);
        notices.clear();  // its user opens it
    }
    notices_changed();
    const HWND window = shown_window(app);
    if (!window) return false;
    if (IsIconic(window)) ShowWindowAsync(window, SW_RESTORE);
    if (SetForegroundWindow(window)) return true;
    FLASHWINFO flash{sizeof(flash), window, FLASHW_TRAY | FLASHW_TIMERNOFG, 3, 0};
    FlashWindowEx(&flash);
    return false;
}

void background_job(HANDLE job) {
    const std::lock_guard<std::mutex> hold(job_lock);
    app_job = job;
    if (job) unanswered = false;
}
void start_in_background(bool on) {
    starts_hidden = on;
    hidden_app = on;
    broker_runs = false;
}
std::wstring app_event_name(const std::filesystem::path& home, const char16_t* what) { return event_name(home, what); }
bool in_background() { return hidden_app || minimized_app(); }
bool ended_unanswered() { return unanswered; }

bool open_running_app(const std::filesystem::path& home) {
    const HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, event_name(home, u"open").c_str());
    if (!event) return false;
    // This process was started by the program the user is in; the running engine and its app were not.
    AllowSetForegroundWindow(ASFW_ANY);
    const bool told = SetEvent(event) != FALSE;
    CloseHandle(event);
    return told;
}

bool running_app(const std::filesystem::path& home) {
    const HANDLE event = OpenEventW(SYNCHRONIZE, FALSE, event_name(home, u"open").c_str());
    if (event) CloseHandle(event);
    return event != nullptr;
}

namespace {
// Ends the app for certain: every process of its job.
void end_job(const char* why) {
    const std::lock_guard<std::mutex> hold(job_lock);
    if (!app_job) return;
    unanswered = true;
    std::osyncstream(std::cerr) << "ANDRODOS_BACKGROUND ended=" << why << "\n";
    TerminateJobObject(app_job, 0);
}
ULONGLONG processor_ms(HANDLE process) {
    FILETIME created, exited, kernel, user;
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) return 0;
    const auto ticks = [](const FILETIME& t) { return (static_cast<ULONGLONG>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    return (ticks(kernel) + ticks(user)) / 10000;
}
}  // namespace

RunWatch::RunWatch(const std::filesystem::path& home, HANDLE process, DWORD app, bool woken) {
    end_ = CreateEventW(nullptr, FALSE, FALSE, event_name(home, u"end").c_str());
    stuck_ = CreateEventW(nullptr, TRUE, FALSE, event_name(home, u"stuck").c_str());
    stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!end_ || !stuck_ || !stop_) return;
    ResetEvent(end_);
    ResetEvent(stuck_);
    thread_ = std::thread([this, process, app, woken] { run(process, app, woken); });
}

RunWatch::~RunWatch() {
    if (stop_) SetEvent(stop_);
    if (thread_.joinable()) thread_.join();
    if (stuck_) ResetEvent(stuck_);  // the manager may hold it at this moment
    for (const HANDLE handle : {end_, stuck_, stop_})
        if (handle) CloseHandle(handle);
}

void RunWatch::run(HANDLE process, DWORD app, bool woken) {
    const ULONGLONG start = GetTickCount64();
    ULONGLONG before = processor_ms(process);
    bool opened = false, stuck = false;
    const HANDLE waits[2] = {stop_, end_};
    for (;;) {
        const DWORD woke = WaitForMultipleObjects(2, waits, FALSE, opened ? INFINITE : kWatchMs);
        if (woke == WAIT_OBJECT_0 + 1) {
            end_job("the user ended it");
            return;
        }
        if (woke != WAIT_TIMEOUT) return;
        const ULONGLONG used = processor_ms(process), passed = GetTickCount64() - start;
        opened = shown_window(app) != nullptr || (woken && broker_runs);
        if (woken && !opened) {
            if (passed >= kWokenMs) end_job("it was woken and did not start");
        } else if (opened) {
            if (stuck) ResetEvent(stuck_);
        } else if (!stuck && ((passed >= kQuietMs && used - before < kIdleMs) || passed >= kStuckMs)) {
            stuck = true;
            SetEvent(stuck_);
            std::osyncstream(std::cerr) << "ANDRODOS_APP_STUCK no window after_s=" << passed / 1000 << " processor_ms=" << used << "\n";
        }
        before = used;
    }
}

bool end_stuck_app(const std::filesystem::path& home) {
    const HANDLE stuck = OpenEventW(SYNCHRONIZE, FALSE, event_name(home, u"stuck").c_str());
    if (!stuck) return false;
    const bool is = WaitForSingleObject(stuck, 0) == WAIT_OBJECT_0;
    CloseHandle(stuck);
    const HANDLE end = is ? OpenEventW(EVENT_MODIFY_STATE, FALSE, event_name(home, u"end").c_str()) : nullptr;
    if (!end) return false;
    const bool told = SetEvent(end) != FALSE;
    CloseHandle(end);
    return told;
}

BackgroundBroker::BackgroundBroker(std::filesystem::path home, DWORD app)
    : home_(std::move(home)), app_(app),
      channel_(4096 + static_cast<size_t>(kLargestIcon) * kLargestIcon * 4, [this](const std::string& message) { return answer(message); }) {
    app_process = app;
}

BackgroundBroker::~BackgroundBroker() {
    if (thread_.joinable()) thread_.join();  // finish() returned true, or it never ran
    for (HANDLE handle : {ready_, stop_})
        if (handle) CloseHandle(handle);
}

std::string BackgroundBroker::open(HANDLE process) {
    if (thread_.joinable()) return "failed";
    ready_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ready_ || !stop_) return "failed";
    thread_ = std::thread([this] { run(); });
    WaitForSingleObject(ready_, INFINITE);
    return window_ ? channel_.open(process, true) : "failed";
}

bool BackgroundBroker::finish() {
    if (thread_.joinable()) {
        SetEvent(stop_);
        if (const HWND window = window_) PostMessageW(window, kStopMessage, 0, 0);  // also ends an open menu
        if (WaitForSingleObject(reinterpret_cast<HANDLE>(thread_.native_handle()), 10000) != WAIT_OBJECT_0) return false;
        thread_.join();
    }
    return channel_.finish();
}

// The user's choice, read at each X: the manager may have changed it meanwhile.
bool BackgroundBroker::wanted() const {
    const std::wstring path = (home_ / L"background.txt").wstring();
    for (int attempt = 0; attempt < 10; ++attempt, Sleep(20)) {
        const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_FILE_NOT_FOUND) return false;
            continue;  // the manager is writing it
        }
        char text[64];
        DWORD count = 0;
        const bool read = ReadFile(file, text, sizeof(text), &count, nullptr) != FALSE;
        CloseHandle(file);
        return read && keeps_running(std::string(text, count));
    }
    return false;
}

std::string BackgroundBroker::answer(const std::string& message) {
    const size_t end = std::min(message.find('\n'), message.size());
    const std::string head = message.substr(0, end);
    const HWND window = window_;
    if (head == "size") return std::to_string(icon_size_.load());
    if (head.compare(0, 9, "identity ") == 0) return identity(head.substr(9), message.substr(std::min(end + 1, message.size())));
    if (head == "closing") return SendMessageW(window, kClosingMessage, 0, 0) == 1 ? "background" : "close";
    if (head == "returning") return SendMessageW(window, kReturningMessage, 0, 0) == 1 ? "ok" : "failed";
    if (head == "ending") {
        SendMessageW(window, kEndingMessage, 0, 0);
        return "ok";
    }
    if (head == "linked") return SendMessageW(window, kLinkedMessage, 0, 0) == 1 ? "ok" : "failed";
    return "failed";
}

std::string BackgroundBroker::identity(const std::string& arguments, const std::string& body) {
    unsigned name = 0, size = 0;
    const char* const end = arguments.data() + arguments.size();
    const auto first = std::from_chars(arguments.data(), end, name);
    if (first.ec != std::errc{} || first.ptr == end || *first.ptr != ' ') return "failed";
    const auto second = std::from_chars(first.ptr + 1, end, size);
    if (second.ec != std::errc{} || second.ptr != end || size == 0 || size > static_cast<unsigned>(kLargestIcon) || name > body.size() ||
        body.size() - name != static_cast<size_t>(size) * size * 4)
        return "failed";
    std::string known;
    std::getline(std::ifstream(home_ / L"app-name.txt", std::ios::binary), known);
    std::string id;
    for (const wchar_t c : home_.filename().wstring()) id += c < 0x80 ? static_cast<char>(c) : '?';
    std::string dotted = body.substr(name);
    draw_notice_dot(dotted, static_cast<int>(size), false);
    Identity made{wide(icon_text(known, body.substr(0, name), id)), make_icon(body.substr(name), static_cast<int>(size)),
        make_icon(dotted, static_cast<int>(size))};
    if (!made.icon) {
        if (made.dotted) DestroyIcon(made.dotted);
        return "failed";
    }
    if (SendMessageW(window_, kIdentityMessage, 0, reinterpret_cast<LPARAM>(&made)) == 1) return "ok";
    DestroyIcon(made.icon);
    if (made.dotted) DestroyIcon(made.dotted);
    return "failed";
}

void BackgroundBroker::run() {
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);  // for the taskbar
    WNDCLASSEXW type{};
    type.cbSize = sizeof(type);
    type.lpfnWndProc = procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = kClass;
    RegisterClassExW(&type);  // a second run in this process finds it registered
    // A window of its own on the desktop, never shown: one for messages only
    // hears neither of a new taskbar nor of the end of the session.
    const HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, kClass, L"AndroDos", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, type.hInstance, this);
    open_event_ = CreateEventW(nullptr, FALSE, FALSE, event_name(home_, u"open").c_str());
    close_event_ = CreateEventW(nullptr, FALSE, FALSE, event_name(home_, u"close").c_str());
    hidden_event_ = CreateEventW(nullptr, TRUE, FALSE, event_name(home_, u"hidden").c_str());
    notice_event_ = CreateEventW(nullptr, TRUE, FALSE, event_name(home_, u"notice").c_str());
    link_event_ = CreateEventW(nullptr, FALSE, FALSE, event_name(home_, u"link").c_str());
    if (window && open_event_ && close_event_ && hidden_event_ && notice_event_ && link_event_) {
        for (HANDLE event : {open_event_, close_event_, hidden_event_, notice_event_, link_event_}) ResetEvent(event);
        taskbar_created_ = RegisterWindowMessageW(L"TaskbarCreated");
        ChangeWindowMessageFilterEx(window, taskbar_created_, MSGFLT_ALLOW, nullptr);  // Explorer's, when this process has higher rights
        const int size = GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForWindow(window));
        icon_size_ = size > 0 && size <= kLargestIcon ? size : 16;
        if (starts_hidden) {  // its icon comes with its picture (kIdentityMessage)
            hidden_ = true;
            SetEvent(hidden_event_);
            SetTimer(window, kIconTimer, kIconMs, nullptr);
            std::osyncstream(std::cerr) << "ANDRODOS_BACKGROUND woken\n";
        }
        window_ = window;
        broker_runs = true;
        notice_window = window;
    }
    SetEvent(ready_);
    while (window_) {
        HANDLE waits[4] = {stop_, open_event_, close_event_, link_event_};
        const DWORD count = open_event_ ? 4 : 1;  // the names are withdrawn while the app ends
        const DWORD woke = MsgWaitForMultipleObjects(count, waits, FALSE, INFINITE, QS_ALLINPUT);
        if (woke == WAIT_OBJECT_0 || woke == WAIT_FAILED) break;
        if (woke == WAIT_OBJECT_0 + 1 && count == 4) bring();
        else if (woke == WAIT_OBJECT_0 + 2 && count == 4) close("manager");
        else if (woke == WAIT_OBJECT_0 + 3 && count == 4) link();
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    notice_window = nullptr;
    remove_icon();
    hidden_app = false;
    withdraw();
    window_ = nullptr;
    if (window) DestroyWindow(window);
    for (HICON* icon : {&icon_, &dotted_icon_, &dot_icon_}) {
        if (*icon) DestroyIcon(*icon);
        *icon = nullptr;
    }
    if (taskbar_) taskbar_->Release();  // the app's windows are gone, and their buttons with them
    taskbar_ = nullptr;
    if (SUCCEEDED(com)) CoUninitialize();
}

LRESULT CALLBACK BackgroundBroker::procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE)
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams));
    auto* self = reinterpret_cast<BackgroundBroker*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->handle(window, message, wparam, lparam) : DefWindowProcW(window, message, wparam, lparam);
}

LRESULT BackgroundBroker::handle(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (taskbar_created_ && message == taskbar_created_) {  // Explorer started anew: its icons are gone
        added_ = false;
        marked_.clear();
        if (hidden_ && !add_icon()) SetTimer(window, kIconTimer, kIconMs, nullptr);
        return 0;
    }
    switch (message) {
    case kIconMessage:
        // NIN_SELECT: a click; NIN_KEYSELECT: Enter or Space; WM_CONTEXTMENU: the right button, the menu key, Shift+F10.
        if (LOWORD(lparam) == NIN_SELECT || LOWORD(lparam) == NIN_KEYSELECT) bring();
        else if (LOWORD(lparam) == WM_CONTEXTMENU) menu(GET_X_LPARAM(wparam), GET_Y_LPARAM(wparam));
        return 0;
    case kClosingMessage:
        if (!closing_ && wanted() && (hidden_ || add_icon())) hide();
        else if (!closing_) shown();  // the choice was taken back while its window was coming
        if (!hidden_ || closing_) withdraw();  // it ends: a new run waits for that
        return hidden_ && !closing_ ? 1 : 0;
    case kReturningMessage:
        if (!hidden_ || GetTickCount64() - user_opened > kUserMs) return 0;
        hidden_app = false;  // the PC's devices, from the activity's onResume
        returning_ = GetTickCount64();
        SetTimer(window, kReturnTimer, kReturnMs, nullptr);
        return 1;
    case kLinkedMessage:
        if (closing_ || GetTickCount64() - user_opened > kUserMs) return 0;
        bring_app_forward(app_);
        return 1;
    case kEndingMessage:
        remove_icon();
        withdraw();
        return 0;
    case kIdentityMessage: {
        auto* made = reinterpret_cast<Identity*>(lparam);
        if (icon_) DestroyIcon(icon_);
        if (dotted_icon_) DestroyIcon(dotted_icon_);
        icon_ = made->icon;
        dotted_icon_ = made->dotted;
        text_ = made->text;
        if (added_ || hidden_) add_icon();
        return 1;
    }
    case kNoticeMessage:
        look_at_notices();
        return 0;
    case kStopMessage:
        EndMenu();
        return 0;
    case WM_TIMER:
        if (wparam == kForceTimer) force();
        else if (wparam == kNoticeTimer) look_at_notices();
        else if (wparam == kIconTimer) {
            if (!hidden_ || add_icon()) KillTimer(window, kIconTimer);
        } else if (wparam == kReturnTimer) {
            if (shown_window(app_)) shown();
            else if (GetTickCount64() - returning_ > kNoWindowMs) {
                KillTimer(window, kReturnTimer);
                hidden_app = true;
            }
        } else if (wparam == kSoonTimer || wparam == kLaterTimer) {
            KillTimer(window, wparam);
            measure((wparam == kSoonTimer ? kSoonMs : kLaterMs) / 1000);
        }
        return 0;
    case WM_ENDSESSION:  // sign-out, shutdown, or Setup that replaces this program
        if (wparam) end_session();
        return 0;
    default:
        return DefWindowProcW(window, message, wparam, lparam);
    }
}

// Whether a notification waits for the user: also when nothing came, as the user may have come to the app since.
void BackgroundBroker::look_at_notices() {
    DWORD front = 0;
    if (const HWND window = GetForegroundWindow()) GetWindowThreadProcessId(window, &front);
    bool on = false;
    {
        const std::lock_guard<std::mutex> hold(notice_lock);
        if (front == app_) notices.clear();
        on = !notices.empty();
    }
    const bool changed = on != dot_;
    const size_t marked = marked_.size();
    if (changed) {
        dot_ = on;
        if (notice_event_) on ? SetEvent(notice_event_) : ResetEvent(notice_event_);
        if (added_) add_icon();
        if (on) SetTimer(window_, kNoticeTimer, kNoticeMs, nullptr);
        else KillTimer(window_, kNoticeTimer);
    }
    mark_windows();
    if (changed || marked_.size() != marked)  // a button may take its mark a moment later
        std::osyncstream(std::cerr) << "ANDRODOS_BACKGROUND notice=" << on << " icon=" << added_ << " taskbar_buttons=" << marked_.size() << "\n";
}

// The dot on the taskbar buttons of the app's windows. Windows draws it over the corner of the button's picture, unless its
// user has small buttons or has turned such marks off.
void BackgroundBroker::mark_windows() {
    if (!dot_ && marked_.empty() && window_icons_.empty()) return;
    if (!taskbar_) {
        if (FAILED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&taskbar_)))) taskbar_ = nullptr;
        else if (FAILED(taskbar_->HrInit())) {
            taskbar_->Release();
            taskbar_ = nullptr;
        }
        if (!taskbar_) return;
    }
    TaskbarWindows list{app_, {}};
    EnumWindows(list_windows, reinterpret_cast<LPARAM>(&list));
    if (!dot_) {
        for (const auto& [window, times] : marked_)
            if (IsWindow(window) && !window_icons_.contains(window)) taskbar_->SetOverlayIcon(window, nullptr, nullptr);
        while (!window_icons_.empty()) unmark_icon(window_icons_.begin()->first);
        marked_.clear();
        return;
    }
    if (!dot_icon_) {
        const int size = icon_size_;
        std::string picture(static_cast<size_t>(size) * static_cast<size_t>(size) * 4, '\0');
        draw_notice_dot(picture, size, true);
        dot_icon_ = make_icon(picture, size);
        if (!dot_icon_) return;
    }
    std::map<HWND, int> now;
    for (const HWND window : list.windows) {
        const auto before = marked_.find(window);
        int times = before == marked_.end() ? 0 : before->second;
        if (window_icons_.contains(window)) mark_icon(window);
        else if (times < kMarkTimes) {
            const HRESULT result = taskbar_->SetOverlayIcon(window, dot_icon_, notice_words());
            if (SUCCEEDED(result)) ++times;
            else {
                if (result != mark_error_) std::osyncstream(std::cerr) << "ANDRODOS_BACKGROUND taskbar mark error=0x" << std::hex << static_cast<unsigned long>(result) << "\n";
                mark_error_ = result;
                if (!times) mark_icon(window);
            }
        }
        if (window_icons_.contains(window)) times = 1;
        if (times) now.emplace(window, times);
    }
    for (auto one = window_icons_.begin(); one != window_icons_.end();) {
        const HWND window = one++->first;
        if (!now.contains(window)) unmark_icon(window);
    }
    marked_ = std::move(now);
}

// Windows 10's taskbar takes a mark only from the process whose window it is, and that one, in its AppContainer, does not
// reach the taskbar. There the dot is drawn into the window's own icon, which the button shows.
void BackgroundBroker::mark_icon(HWND window) {
    WindowIcons& all = window_icons_[window];
    bool changed = false;
    for (size_t i = 0; i < std::size(kIconKinds); ++i) {
        WindowIcon& one = all[i];
        const HICON now = window_icon(window, kIconKinds[i]);
        if (!now || one.dotted == now) continue;
        int size = 0;
        std::string picture = icon_pixels(now, size);
        if (picture.empty()) continue;
        draw_notice_dot(picture, size, false);
        const HICON dotted = make_icon(picture, size);
        if (!dotted) continue;
        if (!set_window_icon(window, kIconKinds[i], dotted)) {
            DestroyIcon(dotted);
            continue;
        }
        if (one.dotted) DestroyIcon(one.dotted);  // the app gave its window another icon meanwhile
        one = {now, dotted};
        changed = true;
        std::osyncstream(std::cerr) << "ANDRODOS_BACKGROUND window icon=" << (kIconKinds[i] == ICON_BIG ? "big" : "small") << " size=" << size
                                    << " taken=" << (window_icon(window, kIconKinds[i]) == dotted) << "\n";
    }
    if (changed) look_again(window);
    if (!all[0].dotted && !all[1].dotted) window_icons_.erase(window);
}

void BackgroundBroker::unmark_icon(HWND window) {
    const auto known = window_icons_.find(window);
    if (known == window_icons_.end()) return;
    for (size_t i = 0; i < std::size(kIconKinds); ++i) {
        const WindowIcon& one = known->second[i];
        if (!one.dotted) continue;
        // A window that does not answer now takes its icon back when it does; until then it still shows this one, which stays.
        const bool answered = !IsWindow(window) || window_icon(window, kIconKinds[i]) != one.dotted || set_window_icon(window, kIconKinds[i], one.before);
        if (answered) DestroyIcon(one.dotted);
    }
    if (IsWindow(window)) look_again(window);
    window_icons_.erase(known);
}

// Adds the icon, or shows a new name or picture in the one that is there.
bool BackgroundBroker::add_icon() {
    if (!icon_) return false;
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = window_;
    data.uID = icon_number(units(home_.wstring()));
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    data.uCallbackMessage = kIconMessage;
    data.hIcon = dot_ && dotted_icon_ ? dotted_icon_ : icon_;
    // What the dot says is also said, to a screen reader too: "<app> - AndroDos", and "New notification" under it.
    wcsncpy_s(data.szTip, (dot_ ? text_ + L"\n" + notice_words() : text_).c_str(), _TRUNCATE);
    if (added_) return Shell_NotifyIconW(NIM_MODIFY, &data) != FALSE;
    for (int attempt = 0; attempt < 3 && !added_; ++attempt) {
        if (attempt) Sleep(200);
        // A busy taskbar may have taken it and answered too late.
        added_ = Shell_NotifyIconW(NIM_ADD, &data) || Shell_NotifyIconW(NIM_MODIFY, &data);
    }
    data.uVersion = NOTIFYICON_VERSION_4;
    if (added_) Shell_NotifyIconW(NIM_SETVERSION, &data);
    else std::osyncstream(std::cerr) << "ANDRODOS_BACKGROUND icon=refused\n";
    return added_;
}

void BackgroundBroker::remove_icon() {
    if (!added_) return;
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = window_;
    data.uID = icon_number(units(home_.wstring()));
    Shell_NotifyIconW(NIM_DELETE, &data);
    added_ = false;
}

void BackgroundBroker::menu(int x, int y) {
    const UiLanguage language = ui_language();
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    const UINT direction = language == UiLanguage::Hebrew ? MF_RIGHTJUSTIFY : 0u;
    // "Open" and "Close", in the manager's words (Strings.Open, Strings.Close).
    AppendMenuW(menu, MF_STRING | direction, kOpen, ui_text(language, L"&\u05E4\u05EA\u05D7", L"&Open", L"&Ouvrir"));
    AppendMenuW(menu, MF_STRING | direction, kClose, ui_text(language, L"&\u05E1\u05D2\u05D5\u05E8", L"&Close", L"&Fermer"));
    SetMenuDefaultItem(menu, kOpen, FALSE);
    SetForegroundWindow(window_);  // else the menu stays when the user clicks elsewhere
    const UINT chosen = static_cast<UINT>(TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN |
        (language == UiLanguage::Hebrew ? TPM_LAYOUTRTL | TPM_RIGHTALIGN : TPM_LEFTALIGN), x, y, window_, nullptr));
    PostMessageW(window_, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (chosen == kOpen) bring();
    else if (chosen == kClose) close("icon");
    else if (added_) {  // back to the icon, for the keyboard
        NOTIFYICONDATAW data{};
        data.cbSize = sizeof(data);
        data.hWnd = window_;
        data.uID = icon_number(units(home_.wstring()));
        Shell_NotifyIconW(NIM_SETFOCUS, &data);
    }
}

void BackgroundBroker::bring() {
    if (closing_) return;
    const bool front = bring_app_forward(app_);
    std::osyncstream(std::cerr) << "ANDRODOS_BACKGROUND open hidden=" << hidden_ << " window_in_front=" << front << "\n";
    if (hidden_) channel_.event("open");
}

// The user's browser gave an address back to the app (AppLinks in AndroDos.Core wrote it beside the app's other choices). The
// app starts the screen for it first: its window would else come back to the screen that waits, which takes that for "cancelled".
void BackgroundBroker::link() {
    const std::filesystem::path file = home_ / L"link.txt";
    std::string url;
    std::getline(std::ifstream(file, std::ios::binary), url);
    std::error_code ignored;
    std::filesystem::remove(file, ignored);
    const bool good = !closing_ && app_link(url);
    std::osyncstream(std::cerr) << "ANDRODOS_BACKGROUND link=" << (good ? "taken" : "refused") << " hidden=" << hidden_ << "\n";  // never the address
    if (!good) return;
    user_asked_app(app_);
    channel_.event("link " + url);
}

void BackgroundBroker::hide() {
    KillTimer(window_, kReturnTimer);
    hidden_app = true;
    if (hidden_) return;  // again before its window came
    hidden_ = true;
    SetEvent(hidden_event_);
    SetTimer(window_, kSoonTimer, kSoonMs, nullptr);
    SetTimer(window_, kLaterTimer, kLaterMs, nullptr);
    std::osyncstream(std::cerr) << "ANDRODOS_BACKGROUND hidden icon=1\n";
}

void BackgroundBroker::shown() {
    if (!hidden_) return;
    hidden_ = false;
    hidden_app = false;
    if (hidden_event_) ResetEvent(hidden_event_);
    for (const UINT_PTR timer : {kIconTimer, kSoonTimer, kLaterTimer, kReturnTimer}) KillTimer(window_, timer);
    remove_icon();
    std::osyncstream(std::cerr) << "ANDRODOS_BACKGROUND shown\n";
}

// The user ends the app: as the X does, and then for certain.
void BackgroundBroker::close(const char* by) {
    if (closing_) return;
    closing_ = true;
    withdraw();
    std::osyncstream(std::cerr) << "ANDRODOS_BACKGROUND close by=" << by << "\n";
    channel_.event("close");
    SetTimer(window_, kForceTimer, kForceMs, nullptr);
}

void BackgroundBroker::withdraw() {
    for (const HANDLE event : {hidden_event_, notice_event_})
        if (event) ResetEvent(event);  // the manager may hold it at this moment
    for (HANDLE* event : {&open_event_, &close_event_, &hidden_event_, &notice_event_, &link_event_}) {
        if (*event) CloseHandle(*event);
        *event = nullptr;
    }
}

void BackgroundBroker::force() {
    KillTimer(window_, kForceTimer);
    end_job("the app did not answer");
}

void BackgroundBroker::end_session() {
    close("session");
    const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, app_);
    const ULONGLONG until = GetTickCount64() + kSessionMs;
    // The app's own messages are answered meanwhile.
    for (ULONGLONG now = GetTickCount64(); process && now < until; now = GetTickCount64()) {
        if (MsgWaitForMultipleObjects(1, &process, FALSE, static_cast<DWORD>(until - now), QS_SENDMESSAGE) != WAIT_OBJECT_0 + 1) break;
        MSG message{};
        PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
    }
    if (process) CloseHandle(process);
    remove_icon();
}

// What an app in the background costs. Commit includes what the runtime reserves up front.
void BackgroundBroker::measure(unsigned after) const {
    constexpr size_t kMegabyte = 1024 * 1024;
    Used job{};
    DWORD processes = 0;
    {
        const std::lock_guard<std::mutex> hold(job_lock);
        std::vector<BYTE> storage(sizeof(JOBOBJECT_BASIC_PROCESS_ID_LIST) + 255 * sizeof(ULONG_PTR));
        auto* list = reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST*>(storage.data());
        if (app_job && QueryInformationJobObject(app_job, JobObjectBasicProcessIdList, list, static_cast<DWORD>(storage.size()), nullptr))
            processes = list->NumberOfProcessIdsInList;
        for (DWORD i = 0; i < processes; ++i) {
            const Used used = memory_of(static_cast<DWORD>(list->ProcessIdList[i]));
            job.working_set += used.working_set;
            job.commit += used.commit;
        }
    }
    const Used app = memory_of(app_), engine = memory_of(GetCurrentProcess());
    std::osyncstream(std::cerr) << "ANDRODOS_BACKGROUND_MEMORY after_s=" << after << " app_working_set_mb=" << app.working_set / kMegabyte
        << " app_commit_mb=" << app.commit / kMegabyte << " job_processes=" << processes << " job_working_set_mb=" << job.working_set / kMegabyte
        << " job_commit_mb=" << job.commit / kMegabyte << " engine_working_set_mb=" << engine.working_set / kMegabyte
        << " engine_commit_mb=" << engine.commit / kMegabyte << "\n";
}

}  // namespace androdos
