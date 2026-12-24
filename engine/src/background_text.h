// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The plain parts of background work (art/framework/BACKGROUND-HOST.md); no
// Windows calls, so that it is tested on every host (engine/tests/background_tests.cpp).
#pragma once
#include <cstdint>
#include <string>

namespace androdos {

// DATA_ROOT\APP_ID\background.txt: whether the X keeps the app running. Only
// what the manager writes for "yes" is a yes.
bool keeps_running(const std::string& file);

// What the icon in the notification area says: the app's name as the manager
// wrote it (known), else as the app calls itself, else `id`; then AndroDos.
std::string icon_text(const std::string& known, const std::string& own, const std::string& id);

// The mark of a notification that was not dealt with: a red dot in a white ring, drawn over size x size pixels of red,
// green, blue and alpha. In the upper right corner of an icon, or (alone) in the middle of an empty picture.
void draw_notice_dot(std::string& rgba, int size, bool alone);

// The name shared by an app's events in the user's session: FNV-1a over the
// UTF-16 units of its folder's full path, with A-Z made small. The manager
// makes the same (AppBackground.EventName in AndroDos.Core).
std::u16string background_event(const std::u16string& folder, const std::u16string& what);

// Whether a link that came back from the user's browser may go to the app (BACKGROUND-HOST.md, "A link that comes back"):
// an address of the app's own kind (its scheme), in printable ASCII. Web addresses, files and Windows' own kinds are not.
bool app_link(const std::string& url);

// A notification icon's number: Windows remembers by it where the user put the icon.
uint32_t icon_number(const std::u16string& folder);

}  // namespace androdos
