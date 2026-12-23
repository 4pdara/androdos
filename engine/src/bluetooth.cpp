// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The PC's Bluetooth for an app (art/framework/BLUETOOTH-HOST.md), outside the
// AppContainer: the two pipes around a session (bluetooth_session.cpp), which
// holds the rules, and a radio (bluetooth_windows.cpp).
//
// Every byte of a command comes from the app and is not trusted: the head is
// checked before its payload is read, and the first bad command ends the
// service. No device, address, name or value is written to the log.
#include <windows.h>
#include <objbase.h>
#include "bluetooth.h"
#include "bluetooth_session.h"
#include "bluetooth_windows.h"
#include "device_access.h"
#include <iostream>
#include <stdexcept>
#include <syncstream>

namespace androdos {
namespace {

// ANDRODOS_BLUETOOTH_TEST, read from the engine's own environment. It replaces
// Windows' radio, never the user's decision.
std::unique_ptr<bluetooth::Radio> open_radio(const std::filesystem::path& home) {
    wchar_t text[8]{};
    const DWORD length = GetEnvironmentVariableW(L"ANDRODOS_BLUETOOTH_TEST", text, 8);
    const std::wstring value = length > 0 && length < 8 ? std::wstring(text, length) : std::wstring();
    const bool test = value == L"1" || value == L"off" || value == L"none";
    std::osyncstream(std::cerr) << "ANDRODOS_BLUETOOTH open source=" << (test ? "test" : "windows") << "\n";
    if (test) return bluetooth::simulated_radio(value == L"1" ? bluetooth::kOn : value == L"off" ? bluetooth::kOff : bluetooth::kNone);
    return bluetooth::windows_radio(home);
}

bool read_all(HANDLE pipe, void* data, size_t size) {
    for (size_t have = 0; have < size;) {
        DWORD count = 0;
        if (!ReadFile(pipe, static_cast<char*>(data) + have, static_cast<DWORD>(size - have), &count, nullptr) || !count) return false;
        have += count;
    }
    return true;
}

}  // namespace

BluetoothBroker::BluetoothBroker(std::filesystem::path home) : home_(std::move(home)) {
    HANDLE their_commands = nullptr, their_events = nullptr;
    const bool made = CreatePipe(&commands_, &their_commands, nullptr, 0) && CreatePipe(&their_events, &events_, nullptr, 256 * 1024) &&
        DuplicateHandle(GetCurrentProcess(), their_commands, GetCurrentProcess(), &child_commands_, 0, TRUE, DUPLICATE_SAME_ACCESS) &&
        DuplicateHandle(GetCurrentProcess(), their_events, GetCurrentProcess(), &child_events_, 0, TRUE, DUPLICATE_SAME_ACCESS);
    const DWORD error = GetLastError();
    for (HANDLE h : {their_commands, their_events})
        if (h) CloseHandle(h);
    if (made) return;
    for (HANDLE h : {commands_, events_, child_commands_, child_events_})
        if (h) CloseHandle(h);
    throw std::runtime_error("Bluetooth pipes: " + std::to_string(error));
}

BluetoothBroker::~BluetoothBroker() {
    finish();
    if (!stopped()) return;  // a thread that would not stop still uses the handles
    for (HANDLE h : {commands_, events_, child_commands_, child_events_})
        if (h) CloseHandle(h);
    if (apartment_) CoDecrementMTAUsage(apartment_);
}

std::vector<std::wstring> BluetoothBroker::environment() const {
    return {L"ANDRODOS_BLUETOOTH=" + std::to_wstring(reinterpret_cast<uintptr_t>(child_commands_)) + L"," +
            std::to_wstring(reinterpret_cast<uintptr_t>(child_events_))};
}

void BluetoothBroker::start() {
    CloseHandle(child_commands_);
    CloseHandle(child_events_);
    child_commands_ = child_events_ = nullptr;
    // The session's threads call Windows' Bluetooth without an apartment of their own.
    if (FAILED(CoIncrementMTAUsage(&apartment_))) apartment_ = nullptr;
    bluetooth::SessionHooks hooks;
    hooks.open = [home = home_] { return open_radio(home); };
    hooks.allowed = [home = home_] { return device_allowed(home, Device::Bluetooth); };
    hooks.write = [events = events_](const bluetooth::Bytes& event) {
        DWORD count = 0;
        return WriteFile(events, event.data(), static_cast<DWORD>(event.size()), &count, nullptr) && count == event.size();
    };
    // The app learns from the end of the pipe that no more comes, also when only its own command ended it.
    hooks.written = [this] {
        CloseHandle(events_);
        events_ = nullptr;
    };
    hooks.log = [](const std::string& line) { std::osyncstream(std::cerr) << "ANDRODOS_BLUETOOTH " + line + "\n"; };
    session_ = std::make_unique<bluetooth::Session>(std::move(hooks));
    session_->start();
    reader_ = std::thread([this] { read_commands(); });
}

void BluetoothBroker::finish() {
    if (finished_.exchange(true) || !session_) return;
    // The app is gone, so its ends of the pipes are closed and a wait on them ends.
    const bool ended = session_->finish();
    const HANDLE handle = reinterpret_cast<HANDLE>(reader_.native_handle());
    for (int attempt = 0; attempt < 40 && WaitForSingleObject(handle, 50) == WAIT_TIMEOUT; ++attempt) CancelSynchronousIo(handle);
    if (WaitForSingleObject(handle, 0) == WAIT_OBJECT_0) reader_.join();
    if (ended && !reader_.joinable()) session_.reset();
    else std::osyncstream(std::cerr) << "ANDRODOS_BLUETOOTH stop=late\n";
}

void BluetoothBroker::read_commands() {
    bluetooth::Head head{};
    while (read_all(commands_, &head, sizeof(head))) {
        // A head that is not one has no payload worth reading; the session says so and ends.
        bluetooth::Bytes payload(bluetooth::valid_command(head) ? head.size : 0);
        if (!payload.empty() && !read_all(commands_, payload.data(), payload.size())) break;
        if (!session_->command(head, payload)) break;
    }
    CloseHandle(commands_);  // what the app still writes fails and does not wait
    commands_ = nullptr;
}

}  // namespace androdos
