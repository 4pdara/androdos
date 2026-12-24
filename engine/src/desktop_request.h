// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What an app asks of the Windows user's desktop (art/framework/ACTIVITY-HOST.md,
// "The Windows user's desktop"): opening a web link in the user's browser and
// saving a file where the user chooses. The engine's part outside the
// AppContainer. See desktop_request.cpp.
#pragma once
#include "background.h"
#include "clipboard.h"
#include "hello.h"
#include "install.h"
#include "media_controls.h"
#include "notifications.h"
#include "proxy.h"
#include "speech.h"
#include "wifi.h"
#include <windows.h>
#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace androdos {

// One run-app process's requests: short lines of text on one inherited pipe,
// answered one at a time on another. Nothing happens without the user: a link
// opens after the user confirmed its address, a file is written where the
// user chose in Windows' own Save dialog. The one thing that is not asked: a
// copy of what the app saved, in Downloads\AndroDos\<the app>, a folder that is
// the app's own there.
class DesktopRequests {
public:
    // home: DATA_ROOT\APP_ID, which the app cannot write to; the files the
    // user chose are remembered there, so the app can open them again in a
    // later run (a persisted grant on a phone).
    explicit DesktopRequests(std::filesystem::path home);
    ~DesktopRequests();
    DesktopRequests(const DesktopRequests&) = delete;
    DesktopRequests& operator=(const DesktopRequests&) = delete;
    HANDLE requests_for_child() const { return child_requests_; }
    HANDLE answers_for_child() const { return child_answers_; }
    // ANDRODOS_DESKTOP=<requests>,<answers>,<engine process id>.
    std::vector<std::wstring> environment() const;
    // After CreateProcess: the child ends are the app's now; process is where
    // the handles of saved files go.
    void start(HANDLE process);
    // After the app process ended: closes an open dialog and stops.
    void finish();
    // Whether nothing of it runs any more (BrokerPointer, broker_pointer.h).
    bool stopped() const { return !thread_.joinable(); }

private:
    void serve();
    std::string answer(const std::string& line);
    std::string link(const std::string& url);
    std::string save(const std::string& name);
    std::string open(const std::string& arguments);
    std::string keep(const std::string& inside);
    std::string kept(const std::string& number, bool whole);
    std::filesystem::path app_folder();
    void close_file(unsigned number);
    std::string device(const std::string& arguments);
    std::string notifications(const std::string& arguments);
    std::string clipboard(const std::string& arguments);
    std::string media(const std::string& arguments);
    std::string speech(const std::string& arguments);
    std::string wifi(const std::string& arguments);
    std::string proxy(const std::string& arguments);
    std::string hello(const std::string& arguments);
    std::string install(const std::string& arguments);
    std::string background(const std::string& arguments);
    std::string settings(const std::string& page);
    void recall();
    void remember();
    std::filesystem::path home_;
    DWORD app_process_ = 0;
    HANDLE requests_ = nullptr, answers_ = nullptr;
    HANDLE child_requests_ = nullptr, child_answers_ = nullptr, app_ = nullptr;
    std::thread thread_;
    std::atomic<DWORD> thread_id_{0};
    std::atomic<bool> finished_{false};
    // The files the user chose; the app names them by number only. One opened
    // in this run is held open, so that its name stays the user's choice.
    // One with a source is a copy in the making (keep): path is its passing
    // name, and it is not one the app may open in a later run.
    struct File { std::wstring path; HANDLE handle = nullptr; std::string source; };
    std::map<unsigned, File> files_;
    unsigned next_file_ = 0;
    // The copies made in this run: the app's own file -> the copy and its last change.
    std::map<std::string, std::pair<std::wstring, uint64_t>> copies_;
    unsigned kept_files_ = 0;
    std::unique_ptr<NotificationBroker> notifications_;
    std::unique_ptr<ClipboardBroker> clipboard_;
    std::unique_ptr<MediaBroker> media_;
    std::unique_ptr<SpeechBroker> speech_;
    std::unique_ptr<BackgroundBroker> background_;
    std::unique_ptr<WifiBroker> wifi_;
    std::unique_ptr<ProxyBroker> proxy_;
    std::unique_ptr<HelloBroker> hello_;
    std::unique_ptr<InstallBroker> install_;
};

}  // namespace androdos
