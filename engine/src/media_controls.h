// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What an app plays, for Windows' media controls (art/framework/MEDIA-HOST.md,
// "The buttons of headphones and keyboards"): the engine's part outside the
// AppContainer. See media_controls.cpp.
#pragma once
#include "app_channel.h"
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

namespace androdos {

class MediaBroker {
public:
    // home: DATA_ROOT\APP_ID; its name is in the identity of the app's windows.
    explicit MediaBroker(const std::filesystem::path& home);
    MediaBroker(const MediaBroker&) = delete;
    MediaBroker& operator=(const MediaBroker&) = delete;
    std::string open(HANDLE process);
    // After the app process ended. False as AppChannel::finish.
    bool finish();

private:
    struct Controls;
    std::string answer(const std::string& message);
    const std::shared_ptr<Controls> controls_;  // what Windows' events use; it outlives them
    std::thread thread_;
    AppChannel channel_;
};

}  // namespace androdos
