// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The file device-access.txt as text (art/framework/DEVICE-ACCESS.md); its
// reading, writing and the question are device_access.cpp.
#pragma once
#include <array>
#include <string>

namespace androdos {

enum class Device { Microphone, Location, Camera, Bluetooth };
enum class DeviceDecision { Unasked, Allowed, Denied };
using DeviceDecisions = std::array<DeviceDecision, 4>;  // by Device

// The file is at most this long; a longer one is not as written.
constexpr size_t kDeviceFileLimit = 256;

const char* device_name(Device device);
// "microphone", "location", "camera", "bluetooth"; false for any other text.
bool device_from_name(const std::string& name, Device& device);

// "<device>=allowed" or "<device>=denied", a line each, each device once at
// most. false, with every device Unasked, for anything else.
bool parse_decisions(const std::string& text, DeviceDecisions& decisions);
std::string format_decisions(const DeviceDecisions& decisions);

}  // namespace androdos
