// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The PC's webcam for an app (art/framework/CAMERA-HOST.md): the engine's
// part outside the AppContainer. See camera.cpp.
#pragma once
#include <windows.h>
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace androdos {

// One run-app process's camera: short lines on one inherited pipe, answered in
// turn on another, and pictures in a section the app can only read. The webcam
// is open only between the app's open and close, and only when the user allowed
// this app the camera (device_access.h).
class CameraBroker {
public:
    // home: DATA_ROOT\APP_ID, where the user's decision is.
    explicit CameraBroker(std::filesystem::path home);
    ~CameraBroker();
    CameraBroker(const CameraBroker&) = delete;
    CameraBroker& operator=(const CameraBroker&) = delete;
    HANDLE requests_for_child() const { return child_requests_; }
    HANDLE answers_for_child() const { return child_answers_; }
    // ANDRODOS_CAMERA=<requests>,<answers>,<engine process id>.
    std::vector<std::wstring> environment() const;
    // After CreateProcess: the child ends are the app's now; process is where
    // the handles of the section and its event go.
    void start(HANDLE process);
    // After the app process ended: closes the webcam and stops.
    void finish();
    // Whether nothing of it runs any more (BrokerPointer, broker_pointer.h).
    bool stopped() const { return !thread_.joinable(); }

private:
    struct Capture;
    void serve();
    std::string answer(const std::string& line);
    std::string open(const std::string& line);
    void close();
    bool make_ring();
    std::filesystem::path home_;
    bool test_ = false, beat_ = false, had_ = false;  // ANDRODOS_CAMERA_TEST=1 and =2; had_: the user allowed it at an open of this run
    HANDLE requests_ = nullptr, answers_ = nullptr;
    HANDLE child_requests_ = nullptr, child_answers_ = nullptr, app_ = nullptr, stopped_ = nullptr;
    // The ring (camera_frame.h), made at the first open and kept for the run.
    HANDLE section_ = nullptr, arrived_ = nullptr;
    void* ring_ = nullptr;
    std::string shared_;  // the app's handles: " <section> <event>"
    std::shared_ptr<Capture> capture_;
    std::thread thread_;
    std::atomic<bool> finished_{false};
};

}  // namespace androdos
