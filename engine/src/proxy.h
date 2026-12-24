// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The PC's proxy for one app (art/framework/FILTERED-NETWORK.md): the
// engine's part outside the AppContainer. See proxy.cpp.
#pragma once
#include "app_channel.h"
#include "proxy_text.h"
#include <winsock2.h>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>

namespace androdos {

class ProxyBroker {
public:
    ProxyBroker();
    ~ProxyBroker();
    // Pipes for the app's process, as AppChannel::open.
    std::string open(HANDLE app, DWORD process);
    bool finish() { return channel_.finish(); }

private:
    struct Detected;  // the network's own script (WPAD), looked for by a thread of its own
    struct Settings { std::string proxy, bypass, script; };
    Settings settings();
    std::string answer(const std::string& message);
    std::string resolve(const std::string& url);
    std::string connect(const std::string& place);
    void* session_ = nullptr;  // WinHTTP's
    std::shared_ptr<Detected> detected_;
    std::set<std::string> offered_;  // the proxies the app was told of: it is connected to no other
    std::map<std::string, ULONGLONG> silent_;  // those that did not answer, and until when they are not asked again
    std::deque<std::pair<unsigned, SOCKET>> given_;  // until the app has its own handle
    unsigned count_ = 0;
    DWORD process_ = 0;
    AppChannel channel_;
};

}  // namespace androdos
