// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The Windows side of BinderHub (binder_hub.h): one hub process of the Windows
// user moves the messages between the processes of apps and of system apps
// (art/framework/SYSTEM-APPS.md "Processes of their own").
//
// A controller (the engine process outside the AppContainer that starts one
// child) connects to the hub's named pipe, which only the Windows user can
// open, and gets two anonymous pipes for its child. The child itself never
// sees the named pipe.
#pragma once
#include "binder_hub.h"
#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace androdos {

// A controller's connection: exists as long as its child may use it.
class HubLink {
public:
    // hello: "app APP_ID" or "system PROCESS". start_hub is called once, when
    // no hub answers. Throws std::runtime_error with the reason.
    HubLink(const std::wstring& pipe, const std::string& version, const std::string& hello, const std::function<void()>& start_hub,
            DWORD wait_ms = 20000);
    ~HubLink();
    HubLink(const HubLink&) = delete;
    HubLink& operator=(const HubLink&) = delete;
    HANDLE from_hub_for_child() const { return from_hub_; }
    HANDLE to_hub_for_child() const { return to_hub_; }
    // ANDRODOS_BINDER and ANDRODOS_UID.
    std::vector<std::wstring> environment() const;
    // The child exists, suspended: the hub learns its PID, and this process
    // lets go of the child's pipes, so that their end is the child's.
    void started(DWORD pid);

private:
    HANDLE pipe_ = nullptr, from_hub_ = nullptr, to_hub_ = nullptr;
    uint32_t user_ = 0, uid_ = 0;
};

class SystemHost {
public:
    struct User { std::string name; uint32_t uid = 0; bool persistent = false; };
    struct Package { uint32_t uid = 0; std::string id, folder; };  // its APKs are at /data/app/<folder> of every system process
    struct Host {
        std::vector<User> users;                                   // in the manifest's order
        std::vector<Package> packages;                             // the apps this device has
        std::string version;                                       // what a controller must name: the manifest's digest
        std::function<HANDLE(uint32_t user, uint32_t process)> start;  // a controller for a system user, or null
        std::function<std::string(const std::string& question)> answer;
        std::function<Package(const std::string& app_id)> install;  // the app's APKs for the system processes; UID 0: refused
        DWORD idle_ms = 30000;                                     // without an app
        bool stays = false;                                        // also without an app, until `stop` is set
        HANDLE stop = nullptr;                                     // ends the hub once no app runs
    };
    explicit SystemHost(Host host);
    // Serves until no app runs for idle_ms (see stays). False: another hub has the pipe.
    // Threads may still run afterwards: the object lives as long as the process.
    bool run(const std::wstring& pipe, SECURITY_ATTRIBUTES* security);

private:
    struct Connection {
        uint32_t process = 0;
        HANDLE to_child = nullptr, from_child = nullptr;
        HANDLE child = nullptr;    // the child itself, to pass handles of files (PROCESS_DUP_HANDLE only)
        std::mutex lock;
        std::condition_variable wake;
        std::deque<BinderHub::Out> queue;
        bool closed = false;
        std::thread writer;
        HANDLE writing = nullptr;  // the writer thread, to end a write that waits
    };
    struct Started { DWORD pid = 0; HANDLE controller = nullptr; };

    void serve(HANDLE pipe);
    bool open(HANDLE pipe, Connection& connection, uint32_t user, uint32_t uid);
    static BinderHub::File take(HANDLE child, uint32_t handle);
    void read(Connection& connection);
    void write(Connection& connection);
    void end(uint32_t process);
    void deliver(BinderHub::Outs outs);
    void start(uint32_t user, uint32_t process);
    void close(Connection& connection);

    const Host host_;
    BinderHub hub_;
    // Held over a call of the hub and the queueing of what it returned, so that
    // every process reads the messages in the hub's order.
    std::mutex turn_;
    std::map<uint32_t, std::shared_ptr<Connection>> connections_;
    std::map<uint32_t, Started> started_;
    std::atomic<bool> stopping_{false};
    std::atomic<unsigned> joining_{0};
};

}  // namespace androdos
