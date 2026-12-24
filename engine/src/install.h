// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Apps that an app wants to install (art/framework/INSTALL-HOST.md): the
// engine's part outside the AppContainer. See install.cpp.
#pragma once
#include "app_channel.h"
#include <atomic>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace androdos {

class InstallBroker {
public:
    // home: DATA_ROOT\APP_ID, which the app cannot write to.
    explicit InstallBroker(std::filesystem::path home);
    ~InstallBroker();
    InstallBroker(const InstallBroker&) = delete;
    InstallBroker& operator=(const InstallBroker&) = delete;
    // Pipes for the app's process, as AppChannel::open, with events; "failed" when nothing here can install.
    std::string open(HANDLE process);
    // After the app process ended. What AndroDos still shows its user stays. False as AppChannel::finish.
    bool finish();

private:
    struct Session {
        std::filesystem::path folder;
        std::map<std::string, std::filesystem::path> files;  // the app's name of a file, ours
        std::vector<HANDLE> locks;                           // committed: nobody writes to the files any more
        bool shown = false;
    };
    std::string answer(const std::string& message);
    std::string begin();
    std::string file(const std::string& arguments, bool write);
    std::string commit(Session& session);
    std::string show(unsigned number, Session& session);
    void forget(std::map<unsigned, Session>::iterator session);
    void watch();
    std::filesystem::path home_, folder_;
    HANDLE app_ = nullptr, stop_ = nullptr;
    std::mutex lock_;
    std::map<unsigned, Session> sessions_;
    unsigned next_ = 0;
    std::thread watcher_;
    AppChannel channel_;
};

}  // namespace androdos
