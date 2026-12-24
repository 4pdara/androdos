// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// An app that goes on after its window closed, and its icon in Windows'
// notification area (art/framework/BACKGROUND-HOST.md): the engine's part
// outside the AppContainer. See background.cpp.
#pragma once
#include "app_channel.h"
#include <windows.h>
#include <array>
#include <atomic>
#include <filesystem>
#include <map>
#include <string>
#include <thread>

struct ITaskbarList3;

namespace androdos {

class BackgroundBroker {
public:
    // home: DATA_ROOT\APP_ID, which the app cannot write to; app: its process id.
    BackgroundBroker(std::filesystem::path home, DWORD app);
    ~BackgroundBroker();
    BackgroundBroker(const BackgroundBroker&) = delete;
    BackgroundBroker& operator=(const BackgroundBroker&) = delete;
    std::string open(HANDLE process);
    // After the app process ended: the icon goes. False as AppChannel::finish.
    bool finish();

private:
    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    LRESULT handle(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    std::string answer(const std::string& message);
    std::string identity(const std::string& arguments, const std::string& body);
    void run();
    bool wanted() const;
    bool add_icon();
    void remove_icon();
    void menu(int x, int y);
    void bring();
    void link();
    void hide();
    void shown();
    void close(const char* by);
    void withdraw();
    void force();
    void end_session();
    void measure(unsigned after) const;
    void look_at_notices();
    void mark_windows();
    void mark_icon(HWND window);
    void unmark_icon(HWND window);
    const std::filesystem::path home_;
    const DWORD app_;
    std::thread thread_;
    HANDLE ready_ = nullptr, stop_ = nullptr;
    std::atomic<HWND> window_{nullptr};
    std::atomic<int> icon_size_{16};
    // Below: the window's thread only.
    HANDLE open_event_ = nullptr, close_event_ = nullptr, hidden_event_ = nullptr, notice_event_ = nullptr, link_event_ = nullptr;
    UINT taskbar_created_ = 0;
    HICON icon_ = nullptr, dotted_icon_ = nullptr, dot_icon_ = nullptr;  // the app's, the same with the dot, the dot alone
    std::wstring text_;
    bool dot_ = false;
    ITaskbarList3* taskbar_ = nullptr;
    std::map<HWND, int> marked_;  // the app's windows whose taskbar buttons have the dot, and how often it was put there
    struct WindowIcon { HICON before = nullptr, dotted = nullptr; };
    using WindowIcons = std::array<WindowIcon, 2>;  // the big and the small one
    std::map<HWND, WindowIcons> window_icons_;  // where the taskbar takes no mark from this process: the window's own icon has it
    HRESULT mark_error_ = S_OK;  // the last one said in the log
    bool hidden_ = false, added_ = false, closing_ = false;
    ULONGLONG returning_ = 0;  // since when its window is awaited
    AppChannel channel_;
};

// The app's window in front, or its taskbar button flashing. Lets the app take
// the foreground itself, too, when it has no window yet: only after the user
// asked for the app.
bool bring_app_forward(DWORD app);
// The dot (BACKGROUND-HOST.md): a notification of the app that its user has not dealt with, by its key. It goes with the
// notification, and when the user opens the app or is in it.
void notice_shown(unsigned key);
void notice_gone(unsigned key);
// The user chose a button of its notification: the app stays where it is, and
// may come forward if that is what the button does.
void user_asked_app(DWORD app);

// One engine process runs one app; its job, null once the app ended.
void background_job(HANDLE job);
// Whether the app is not on the screen: hidden behind its icon, or minimised (WINDOW-HOST.md). What it may then use of the PC's
// devices is decided by who asks (DEVICE-ACCESS.md, "Off the screen").
bool in_background();
// The next run starts without a window, behind its icon: something was sent to the app, and nobody opened it
// (BACKGROUND-HOST.md, "Woken"). False: as always.
void start_in_background(bool on);
// The name of an app's event, or of the system apps' (home: DATA_ROOT\.system).
std::wstring app_event_name(const std::filesystem::path& home, const char16_t* what);

// An app from its first moment, also while it cannot answer yet (BACKGROUND-HOST.md, "An app that never opens"): the
// user's event "end" ends it, and "stuck" is set when it has shown no window for too long. BackgroundBroker knows the
// app only once its code runs. Not for system apps' processes, which have no window.
class RunWatch {
public:
    // woken: it starts without a window (start_in_background).
    RunWatch(const std::filesystem::path& home, HANDLE process, DWORD app, bool woken);
    ~RunWatch();
    RunWatch(const RunWatch&) = delete;
    RunWatch& operator=(const RunWatch&) = delete;

private:
    void run(HANDLE process, DWORD app, bool woken);
    HANDLE end_ = nullptr, stuck_ = nullptr, stop_ = nullptr;
    std::thread thread_;
};
// Ends a run of the app that is stuck without a window. False when none is.
bool end_stuck_app(const std::filesystem::path& home);

// The user closed the app and it did not end: the engine ended it.
bool ended_unanswered();
// A second run of an app that runs: its window opens. False when none runs.
bool open_running_app(const std::filesystem::path& home);
// Whether one runs that is not ending.
bool running_app(const std::filesystem::path& home);

}  // namespace androdos
