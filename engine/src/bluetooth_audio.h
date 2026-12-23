// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#pragma once
#include "bluetooth_wire.h"
#include <windows.h>
#include <functional>
#include <memory>

struct IMMDeviceEnumerator;

namespace androdos::bluetooth {

// The Bluetooth headphones and headsets Windows can play to now. Windows says
// of each a container, the number all parts of one device share, and not its
// address; bluetooth_windows.cpp knows which device that is.
struct SoundEndpoint {
    GUID container{};
    uint8_t profile = 0;  // kMedia or kCalls
};
std::vector<SoundEndpoint> sound_endpoints();

// Calls changed, from Windows' thread, when the list may have changed.
class SoundWatch {
public:
    explicit SoundWatch(std::function<void()> changed);
    ~SoundWatch();
    SoundWatch(const SoundWatch&) = delete;
    SoundWatch& operator=(const SoundWatch&) = delete;

private:
    class Client;
    IMMDeviceEnumerator* devices_ = nullptr;
    Client* client_ = nullptr;
};

}  // namespace androdos::bluetooth
