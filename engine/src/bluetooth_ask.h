// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What the Windows user is asked about an app's Bluetooth besides the decision
// itself (device_access.h): pairing with a device and turning the radio on.
#pragma once
#include <atomic>
#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>

namespace androdos::bluetooth {

// All of it on one thread, one box at a time. A box closes, as if the user had
// said no, when stop is requested or over is set.
class Questions {
public:
    explicit Questions(std::filesystem::path home) : home_(std::move(home)) {}
    // After two refusals in a row the app is not asked about again in this run.
    bool pairing(std::stop_token stop, const std::wstring& device);
    bool turning_on(std::stop_token stop);
    // Whether the device shows this code too.
    bool same_code(std::stop_token stop, const std::atomic<bool>& over, const std::wstring& device, const std::wstring& code);
    // The code the user reads from the device.
    std::optional<std::wstring> code(std::stop_token stop, const std::atomic<bool>& over, const std::wstring& device);
    // A code the user types on the device, shown until the device has it.
    void show_code(std::stop_token stop, const std::atomic<bool>& over, const std::wstring& device, const std::wstring& code);

private:
    bool ask(std::stop_token stop, const std::wstring& text, int& refusals);
    std::filesystem::path home_;
    int pairing_refused_ = 0, turning_on_refused_ = 0;
};

}  // namespace androdos::bluetooth
