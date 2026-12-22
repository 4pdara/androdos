// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Pipes between the engine and one app for one thing the app uses often
// (notifications, the clipboard): made when the app asks for them on the
// desktop pipe (desktop_request.cpp), so that a dialog there never holds them up.
#pragma once
#include <windows.h>
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace androdos {

// Every message, both ways, is its length (4 bytes, little endian) and that
// many bytes. What the app writes is not trusted: a message longer than
// `longest` ends the channel. A thread of the engine answers in turn.
class AppChannel {
public:
    using Handler = std::function<std::string(const std::string&)>;
    AppChannel(size_t longest, Handler handler) : longest_(longest), handler_(std::move(handler)) {}
    ~AppChannel();  // after finish() returned true, or without open()
    AppChannel(const AppChannel&) = delete;
    AppChannel& operator=(const AppChannel&) = delete;
    // Once: "handles <requests> <answers>[ <events>]", values of handles in the
    // app process (opened with PROCESS_DUP_HANDLE), or "failed".
    std::string open(HANDLE app, bool events);
    // An event for the app, from any thread.
    bool event(const std::string& message);
    // After the app process ended. False: the thread did not stop and still
    // uses this object, which must then not be destroyed.
    bool finish();

private:
    void serve();
    bool receive(std::string& message);
    static bool send(HANDLE pipe, const std::string& message);
    const size_t longest_;
    const Handler handler_;
    std::mutex event_turn_;
    std::atomic<bool> finished_{false};
    std::thread thread_;
    HANDLE requests_ = nullptr, answers_ = nullptr, events_ = nullptr;
};

}  // namespace androdos
