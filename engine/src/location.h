// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The PC's location for an app (art/framework/LOCATION-HOST.md): the
// engine's part outside the AppContainer. See location.cpp.
#pragma once
#include <windows.h>
#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "location_wire.h"

namespace androdos {

class LocationSource;
struct LocationInbox;

// One run-app process's location. The app writes commands (query, listen,
// stop) to one inherited pipe and reads states and positions from another.
// Windows' location is open only while the app listens, and only when the
// user allowed it for this app (device_access.h).
class LocationBroker {
public:
    // home: DATA_ROOT\APP_ID, which the app cannot write to.
    explicit LocationBroker(std::filesystem::path home);
    ~LocationBroker();
    LocationBroker(const LocationBroker&) = delete;
    LocationBroker& operator=(const LocationBroker&) = delete;
    HANDLE commands_for_child() const { return child_commands_; }
    HANDLE records_for_child() const { return child_records_; }
    // ANDRODOS_LOCATION=<commands>,<records>.
    std::vector<std::wstring> environment() const;
    // After CreateProcess: the child ends are the app's now.
    void start();
    // After the app process ended: closes Windows' location and stops.
    void finish();
    // Whether nothing of it runs any more (BrokerPointer, broker_pointer.h).
    bool stopped() const { return !reader_.joinable() && !server_.joinable(); }

private:
    void read_commands();
    void serve();
    bool write(const location_wire::Record& record);
    std::filesystem::path home_;
    HANDLE commands_ = nullptr, records_ = nullptr;
    HANDLE child_commands_ = nullptr, child_records_ = nullptr;
    std::thread reader_, server_;
    std::atomic<bool> finished_{false};
    std::shared_ptr<LocationInbox> inbox_;  // what the server thread waits for
};

}  // namespace androdos
