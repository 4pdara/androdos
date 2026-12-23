// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The PC's microphone for an app (art/framework/MEDIA-HOST.md, "The
// microphone"; the rules are art/framework/DEVICE-ACCESS.md's). The engine's
// part outside the AppContainer. See microphone.cpp.
#pragma once
#include <windows.h>
#include <atomic>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>
#include "microphone_protocol.h"

namespace androdos {

// One run-app process's microphone: requests of fixed size on one inherited
// pipe, answers on another, and the sound in a section the app can only read.
// The device is open only while the app records.
class MicrophoneBroker {
public:
    // home: DATA_ROOT\APP_ID, which holds the user's decision.
    explicit MicrophoneBroker(std::filesystem::path home);
    ~MicrophoneBroker();
    MicrophoneBroker(const MicrophoneBroker&) = delete;
    MicrophoneBroker& operator=(const MicrophoneBroker&) = delete;
    // Handles the app process inherits: requests (write), answers (read), the section (read) and "there is sound" (wait).
    std::vector<HANDLE> handles_for_child() const { return {child_requests_, child_answers_, child_section_, child_data_}; }
    // ANDRODOS_MICROPHONE=<requests>,<answers>,<section>,<data>.
    std::vector<std::wstring> environment() const;
    // After CreateProcess: the child ends are the app's now.
    void start();
    // After the app process ended: closes the device and stops.
    void finish();
    // Whether nothing of it runs any more (BrokerPointer, broker_pointer.h).
    bool stopped() const { return !thread_.joinable(); }

private:
    struct Stream {
        std::thread thread;
        HANDLE stop = nullptr, opened = nullptr;
        std::atomic<uint32_t> status{microphone::kFailed};
    };
    void serve();
    microphone::Answer answer(const microphone::Request& request);
    void record(uint32_t index, microphone::Request request);
    void stop(uint32_t index);
    void close_handles();
    std::filesystem::path home_;
    bool test_ = false;  // ANDRODOS_MICROPHONE_TEST=1: the test tone instead of a device
    bool beat_ = false;  // =2: with a rest in every second
    HANDLE requests_ = nullptr, answers_ = nullptr, section_ = nullptr, data_ = nullptr;
    HANDLE child_requests_ = nullptr, child_answers_ = nullptr, child_section_ = nullptr, child_data_ = nullptr;
    uint8_t* view_ = nullptr;
    Stream streams_[microphone::kStreams];
    uint32_t generation_ = 0;
    std::atomic<uint64_t> used_{0};  // when the app last recorded (GetTickCount64), or 0
    std::thread thread_;
    std::atomic<bool> finished_{false};
};

}  // namespace androdos
