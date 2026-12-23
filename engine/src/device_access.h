// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Whether the Windows user lets an app use the PC's microphone, location,
// camera or Bluetooth (art/framework/DEVICE-ACCESS.md). The engine's part outside the
// AppContainer; see device_access.cpp.
#pragma once
#include "device_decisions.h"
#include <windows.h>
#include <filesystem>
#include <string>

namespace androdos {

// home: DATA_ROOT\APP_ID, which the app cannot write to. Both read the file
// anew. Any error, and a file that is not as written, is not Allowed.
DeviceDecision device_decision(const std::filesystem::path& home, Device device);
inline bool device_allowed(const std::filesystem::path& home, Device device) {
    return device_decision(home, device) == DeviceDecision::Allowed;
}
// The same for a device in use, or about to be. Off the screen (in_background())
// the camera is off, and the others go on only when they were in use before.
bool device_usable(const std::filesystem::path& home, Device device, bool in_use);
// Asks the user when there is no decision yet and keeps the answer. Closing the
// question without an answer is Denied for this time and is not kept; after two
// of those the app is not asked about again in this run. One question at a time;
// it closes when its thread's windows get WM_CLOSE. title is only the caption:
// the question itself names the app by what the manager wrote in home\app-name.txt
// (its name, then its package), else by home's name.
DeviceDecision ask_device(const std::filesystem::path& home, Device device, const std::wstring& title);

// The app as the manager knows it, never as it calls itself while it runs:
// its name, then its package on a line of its own (left to right).
std::wstring app_name(const std::filesystem::path& home);
// Windows' message box with Yes, No (the default) and Cancel, on top of the
// app; Yes cannot be pressed in the first second. Any question about an app.
int ask_user(const std::wstring& text, const std::wstring& title);

}  // namespace androdos
