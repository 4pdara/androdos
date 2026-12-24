// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "background_text.h"
#include "notification_text.h"
#include <algorithm>

namespace androdos {
namespace {

constexpr size_t kLongestName = 64;

uint64_t folder_hash(const std::u16string& folder) {
    uint64_t hash = 14695981039346656037ull;
    for (char16_t c : folder) {
        if (c >= u'A' && c <= u'Z') c = static_cast<char16_t>(c + 32);
        hash = (hash ^ static_cast<uint64_t>(c)) * 1099511628211ull;
    }
    return hash;
}

struct Colour { int red, green, blue; };
constexpr Colour kRing{255, 255, 255}, kDot{217, 48, 37};

// A colour that covers `part` of 16 parts of the pixel, over what is there.
void cover(std::string& rgba, size_t at, Colour colour, int part) {
    const int under = static_cast<unsigned char>(rgba[at + 3]) * (16 - part);  // of 255 * 16
    const int over = 255 * part, all = under + over;
    if (!part) return;
    const int values[3] = {colour.red, colour.green, colour.blue};
    for (size_t i = 0; i < 3; ++i) {
        const int before = static_cast<unsigned char>(rgba[at + i]);
        rgba[at + i] = static_cast<char>(static_cast<unsigned char>((values[i] * over + before * under + all / 2) / all));
    }
    rgba[at + 3] = static_cast<char>(static_cast<unsigned char>((all + 8) / 16));
}

}  // namespace

void draw_notice_dot(std::string& rgba, int size, bool alone) {
    if (size < 8 || size > 256 || rgba.size() != static_cast<size_t>(size) * static_cast<size_t>(size) * 4) return;
    const int across = alone ? size * 3 / 4 : std::max(8, size * 9 / 16), ring = std::max(1, size / 16);
    // In eighths of a pixel; each pixel is looked at in 16 places.
    const int middle_x = alone ? size * 4 : size * 8 - across * 4, middle_y = alone ? size * 4 : across * 4;
    const int outside = across * 4, inside = outside - ring * 8;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            int in_ring = 0, in_dot = 0;
            for (int place = 0; place < 16; ++place) {
                const int dx = x * 8 + 1 + place % 4 * 2 - middle_x, dy = y * 8 + 1 + place / 4 * 2 - middle_y;
                const int far = dx * dx + dy * dy;
                in_ring += far <= outside * outside;
                in_dot += far <= inside * inside;
            }
            const size_t at = (static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4;
            cover(rgba, at, kRing, in_ring);
            cover(rgba, at, kDot, in_dot);
        }
    }
}

bool keeps_running(const std::string& file) { return file == "close=background\n"; }

std::string icon_text(const std::string& known, const std::string& own, const std::string& id) {
    std::string name = notification_text(known, kLongestName, TextKind::Name);
    if (name.empty()) name = notification_text(own, kLongestName, TextKind::Name);
    return (name.empty() ? id : name) + " \xE2\x80\x93 AndroDos";
}

std::u16string background_event(const std::u16string& folder, const std::u16string& what) {
    std::u16string digits;
    for (uint64_t rest = folder_hash(folder); rest || digits.empty(); rest /= 10)
        digits.insert(digits.begin(), static_cast<char16_t>(u'0' + rest % 10));
    return u"Local\\AndroDos.App." + digits + u"." + what;
}

bool app_link(const std::string& url) {
    const size_t colon = url.find(':');
    if (url.size() > 8000 || colon == std::string::npos || colon < 2 || colon > 200) return false;
    std::string scheme;
    for (size_t i = 0; i < colon; ++i) {
        const char c = url[i] >= 'A' && url[i] <= 'Z' ? static_cast<char>(url[i] + 32) : url[i];
        const bool letter = c >= 'a' && c <= 'z';
        if (!letter && (i == 0 || !((c >= '0' && c <= '9') || c == '+' || c == '.' || c == '-'))) return false;
        scheme += c;
    }
    for (const char* other : {"http", "https", "file", "content", "javascript", "data", "blob", "about", "intent", "android-app", "ws", "wss", "ftp"})
        if (scheme == other) return false;
    for (const char c : url)
        if (c < 0x21 || c > 0x7e) return false;
    return true;
}

uint32_t icon_number(const std::u16string& folder) {
    const uint64_t hash = folder_hash(folder);
    const uint32_t number = static_cast<uint32_t>(hash ^ (hash >> 32));
    return number ? number : 1;
}

}  // namespace androdos
