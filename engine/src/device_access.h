// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Whether the Windows user lets an app use the PC's microphone, location or
// camera (art/framework/DEVICE-ACCESS.md). The engine's part outside the
// AppContainer; see device_access.cpp.
#pragma once
#include <windows.h>
#include <filesystem>
#include <string>

namespace androdos {

enum class Device { Microphone, Location, Camera };
enum class DeviceDecision { Unasked, Allowed, Denied };

// "microphone", "location", "camera"; false for any other text.
bool device_from_name(const std::string& name, Device& device);

// home: DATA_ROOT\APP_ID, which the app cannot write to. Both read the file
// anew. Any error, and a file that is not as written, is not Allowed.
DeviceDecision device_decision(const std::filesystem::path& home, Device device);
inline bool device_allowed(const std::filesystem::path& home, Device device) {
    return device_decision(home, device) == DeviceDecision::Allowed;
}
// Asks the user when there is no decision yet and keeps the answer. Closing the
// question without an answer is Denied for this time and is not kept.
DeviceDecision ask_device(const std::filesystem::path& home, Device device, const std::wstring& title);

}  // namespace androdos
