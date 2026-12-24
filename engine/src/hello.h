// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Windows Hello for one app (art/framework/HELLO-HOST.md): the engine's part
// outside the AppContainer. See hello.cpp.
#pragma once
#include "app_channel.h"
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

namespace androdos {

// What can check that the PC's user is there. state and verify come from two threads.
class HelloVerifier {
public:
    virtual ~HelloVerifier() = default;
    // ready | none | unset | blocked | busy
    virtual std::string state() = 0;
    // Asks the user and waits, until stop is set: verified | canceled | locked, or why it cannot be asked (as state).
    virtual std::string verify(DWORD app, const std::wstring& message, HANDLE stop) = 0;
};
std::unique_ptr<HelloVerifier> windows_hello();  // hello_windows.cpp

class HelloBroker {
public:
    // home: DATA_ROOT\APP_ID, where the app's name is. app: its process.
    HelloBroker(std::filesystem::path home, DWORD app);
    ~HelloBroker();
    HelloBroker(const HelloBroker&) = delete;
    HelloBroker& operator=(const HelloBroker&) = delete;
    // Pipes for the app's process, as AppChannel::open, with events.
    std::string open(HANDLE process) { return channel_.open(process, true); }
    // After the app process ended: closes a question. False as AppChannel::finish.
    bool finish();

private:
    std::string answer(const std::string& message);
    std::string verify(const std::string& arguments);
    std::filesystem::path home_;
    DWORD app_;
    std::unique_ptr<HelloVerifier> verifier_;
    HANDLE stop_ = nullptr;
    std::string asked_;              // the number of the last question; the channel's thread alone
    std::atomic<bool> asking_{false}, finished_{false};
    std::thread question_;
    AppChannel channel_;
};

}  // namespace androdos
