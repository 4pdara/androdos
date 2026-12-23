// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The PC's Bluetooth for an app (art/framework/BLUETOOTH-HOST.md): the
// engine's part outside the AppContainer. See bluetooth.cpp.
#pragma once
#include <windows.h>
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace androdos {

namespace bluetooth { class Session; }

// One run-app process's Bluetooth. The app writes commands to one inherited
// pipe and reads events from another. Windows' Bluetooth is touched only once
// the app asks, and used only when the user allowed it for this app
// (device_access.h).
class BluetoothBroker {
public:
    // home: DATA_ROOT\APP_ID, which the app cannot write to.
    explicit BluetoothBroker(std::filesystem::path home);
    ~BluetoothBroker();
    BluetoothBroker(const BluetoothBroker&) = delete;
    BluetoothBroker& operator=(const BluetoothBroker&) = delete;
    HANDLE commands_for_child() const { return child_commands_; }
    HANDLE events_for_child() const { return child_events_; }
    // ANDRODOS_BLUETOOTH=<commands>,<events>.
    std::vector<std::wstring> environment() const;
    // After CreateProcess: the child ends are the app's now.
    void start();
    // After the app process ended: ends scans and connections and stops.
    void finish();
    // Whether nothing of it runs any more (BrokerPointer, broker_pointer.h).
    bool stopped() const { return !reader_.joinable() && !session_; }

private:
    void read_commands();
    std::filesystem::path home_;
    HANDLE commands_ = nullptr, events_ = nullptr;
    HANDLE child_commands_ = nullptr, child_events_ = nullptr;
    CO_MTA_USAGE_COOKIE apartment_ = nullptr;
    std::unique_ptr<bluetooth::Session> session_;
    std::thread reader_;
    std::atomic<bool> finished_{false};
};

}  // namespace androdos
