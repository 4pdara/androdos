// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "device_decisions.h"
#include <iterator>

namespace androdos {
namespace {
constexpr const char* kNames[] = {"microphone", "location", "camera", "bluetooth"};
}

const char* device_name(Device device) { return kNames[static_cast<size_t>(device)]; }

bool device_from_name(const std::string& name, Device& device) {
    for (size_t i = 0; i < std::size(kNames); ++i) {
        if (name != kNames[i]) continue;
        device = static_cast<Device>(i);
        return true;
    }
    return false;
}

bool parse_decisions(const std::string& text, DeviceDecisions& decisions) {
    decisions.fill(DeviceDecision::Unasked);
    DeviceDecisions read = decisions;
    if (text.size() > kDeviceFileLimit) return false;
    for (size_t at = 0; at < text.size();) {
        const size_t end = text.find('\n', at), equals = text.find('=', at);
        Device device{};
        if (end == std::string::npos || equals == std::string::npos || equals > end || !device_from_name(text.substr(at, equals - at), device)) return false;
        const std::string value = text.substr(equals + 1, end - equals - 1);
        DeviceDecision& decision = read[static_cast<size_t>(device)];
        if (decision != DeviceDecision::Unasked || (value != "allowed" && value != "denied")) return false;
        decision = value == "allowed" ? DeviceDecision::Allowed : DeviceDecision::Denied;
        at = end + 1;
    }
    decisions = read;
    return true;
}

std::string format_decisions(const DeviceDecisions& decisions) {
    std::string text;
    for (size_t i = 0; i < decisions.size(); ++i)
        if (decisions[i] != DeviceDecision::Unasked) text += std::string(kNames[i]) + (decisions[i] == DeviceDecision::Allowed ? "=allowed\n" : "=denied\n");
    return text;
}

}  // namespace androdos
