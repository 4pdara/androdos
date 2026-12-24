// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The PC's Wi-Fi for one app (art/framework/WIFI-HOST.md): the engine's part
// outside the AppContainer. See wifi.cpp.
#pragma once
#include "app_channel.h"
#include "wifi_text.h"
#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace androdos {

// A Wi-Fi radio. Used by one thread.
class WifiRadio {
public:
    enum class Answer { Done, None, Blocked, Failed };  // None: the PC has no Wi-Fi; Blocked: Windows' privacy setting keeps programs from it
    virtual ~WifiRadio() = default;
    virtual Answer connection(WifiNetwork& network, bool& connected) = 0;
    virtual Answer scan() = 0;
    virtual Answer results(std::vector<WifiNetwork>& networks) = 0;
    // Connects the PC, and remembers what it was connected to; waits until it is, or stop.
    virtual Answer join(const WifiNetwork& network, const std::string& passphrase, const std::atomic<bool>& stop) = 0;
    // Back to what the PC was connected to before join, unless its user went elsewhere meanwhile.
    virtual void leave() = 0;
};
std::unique_ptr<WifiRadio> windows_wifi();  // wifi_windows.cpp

class WifiBroker {
public:
    // home: DATA_ROOT\APP_ID, where the user's decision about the location is. title: of the question's window.
    WifiBroker(std::filesystem::path home, std::function<std::wstring()> title);
    ~WifiBroker();
    // Pipes for the app's process, as AppChannel::open.
    std::string open(HANDLE process) { return channel_.open(process, false); }
    // After the app process ended: closes a question, and the PC goes back to its own network. False as AppChannel::finish.
    bool finish();

private:
    std::string answer(const std::string& message);
    std::string join(const std::string& message);
    std::filesystem::path home_;
    std::function<std::wstring()> title_;
    std::unique_ptr<WifiRadio> radio_;
    std::atomic<bool> stop_{false};
    std::atomic<DWORD> asking_{0};  // the thread with the question
    unsigned declined_ = 0;
    std::string joined_;  // the name of the network the PC was connected to for the app
    AppChannel channel_;
};

}  // namespace androdos
