// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The Windows clipboard for one app (art/framework/ACTIVITY-HOST.md, "The
// clipboard"): the engine's part outside the AppContainer. See clipboard.cpp.
#pragma once
#include "app_channel.h"
#include <string>

namespace androdos {

class ClipboardBroker {
public:
    // app: the app's process id.
    explicit ClipboardBroker(DWORD app);
    std::string open(HANDLE process) { return channel_.open(process, false); }
    bool finish() { return channel_.finish(); }

private:
    std::string answer(const std::string& message);
    std::string set(const std::string& text, bool sensitive);
    std::string clear();
    std::string get(bool contents);
    bool in_front() const;
    const DWORD app_;
    // The state of Windows' clipboard that the app's own clip stands for: as
    // long as nothing else was copied since, the app reads its own.
    DWORD known_;
    bool ours_ = false;  // that state is text this app put there
    AppChannel channel_;
};

}  // namespace androdos
