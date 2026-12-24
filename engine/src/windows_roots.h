// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The certificates this PC trusts beside those of every Windows, for apps
// (art/framework/FILTERED-NETWORK.md). See windows_roots.cpp.
#pragma once
#include <filesystem>
#include <functional>
#include <string>

namespace androdos {

struct WindowsRoots {
    size_t added = 0;    // certificates the app trusts beside Android's
    size_t refused = 0;  // in Windows' lists, and not one for a web site's certificate
    bool made = false;   // the folder was written now
};
// Makes folder what the app sees as /system/etc/security/cacerts: Android's files and the PC's own certificates. Without any
// of the PC's own there is no folder (and one from before goes). Written anew only when one of the two lists changed.
// `readable` lets the app read the folder (true) or a file in it: nothing beside the app's data is readable for it by itself.
WindowsRoots stage_windows_roots(const std::filesystem::path& android, const std::filesystem::path& folder,
                                 const std::function<void(const std::filesystem::path&, bool)>& readable);

}  // namespace androdos
