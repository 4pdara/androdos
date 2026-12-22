// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What an app's notification becomes for Windows; no Windows calls, so that it
// is tested on every host (engine/tests/notification_tests.cpp).
#pragma once
#include <cstdint>
#include <string>

namespace androdos {

// Name: an app's name, also without what is invisible or turns text around, so
// that it cannot be written to look like another. Line: line ends become spaces.
enum class TextKind { Name, Line, Lines };

// Valid UTF-8 of at most `most` characters: what is not UTF-8, not allowed in
// XML or a control character is left out.
std::string notification_text(const std::string& utf8, size_t most, TextKind kind);

// The toast's XML. title and text as notification_text gives them; key is ours.
std::string toast_xml(unsigned key, const std::string& title, const std::string& text, bool sound);

// A PNG (RGBA, stored) of size x size pixels, 4 bytes each: red, green, blue, alpha.
std::string png_of(const std::string& rgba, unsigned size);

// How often an app may change what Windows shows, whatever it posts: 20 at
// once and 5 a second; of them 3 popups at once and one every 4 seconds.
// Times in milliseconds of one clock.
class NotificationLimit {
public:
    bool change(uint64_t now) { return take(changes_, now, 20, 200); }
    bool popup(uint64_t now) { return take(popups_, now, 3, 4000); }

private:
    struct Bucket { uint64_t left = 0, since = 0; bool started = false; };
    static bool take(Bucket& bucket, uint64_t now, uint64_t most, uint64_t each);
    Bucket changes_, popups_;
};

// notifications.txt: the user's decision about one app.
enum class NotificationDecision { Unasked, Allowed, Denied };
// Anything but what notification_file writes is Denied.
NotificationDecision parse_notification_file(const std::string& text);
std::string notification_file(NotificationDecision decision);

}  // namespace androdos
