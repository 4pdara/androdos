// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "notification_text.h"
#include <algorithm>

namespace androdos {
namespace {

// The next code point of strict UTF-8, or 0xFFFFFFFF for one byte that is not.
uint32_t next(const std::string& s, size_t& at) {
    const auto byte = [&](size_t i) { return i < s.size() ? static_cast<unsigned char>(s[i]) : 0u; };
    const uint32_t first = byte(at++);
    if (first < 0x80) return first;
    const int more = first >= 0xC2 && first < 0xE0 ? 1 : first >= 0xE0 && first < 0xF0 ? 2 : first >= 0xF0 && first < 0xF5 ? 3 : 0;
    if (!more) return 0xFFFFFFFF;
    uint32_t c = first & (0x3Fu >> more);
    for (int i = 0; i < more; ++i) {
        const uint32_t b = byte(at + static_cast<size_t>(i));
        if ((b & 0xC0) != 0x80) return 0xFFFFFFFF;
        c = c << 6 | (b & 0x3F);
    }
    if (c < (more == 1 ? 0x80u : more == 2 ? 0x800u : 0x10000u) || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) return 0xFFFFFFFF;
    at += static_cast<size_t>(more);
    return c;
}

void append(std::string& out, uint32_t c) {
    if (c < 0x80) out += static_cast<char>(c);
    else if (c < 0x800) { out += static_cast<char>(0xC0 | c >> 6); out += static_cast<char>(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { out += static_cast<char>(0xE0 | c >> 12); out += static_cast<char>(0x80 | (c >> 6 & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F)); }
    else { out += static_cast<char>(0xF0 | c >> 18); out += static_cast<char>(0x80 | (c >> 12 & 0x3F)); out += static_cast<char>(0x80 | (c >> 6 & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F)); }
}

std::string escaped(const std::string& text) {
    std::string out;
    for (const char c : text) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            default: out += c;
        }
    }
    return out;
}

void big_endian(std::string& out, uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) out += static_cast<char>(v >> shift);
}

void chunk(std::string& png, const std::string& type, const std::string& data) {
    big_endian(png, static_cast<uint32_t>(data.size()));
    const std::string body = type + data;
    uint32_t crc = 0xFFFFFFFF;
    for (const char c : body) {
        crc ^= static_cast<unsigned char>(c);
        for (int i = 0; i < 8; ++i) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0u);
    }
    png += body;
    big_endian(png, ~crc);
}

}  // namespace

std::string notification_text(const std::string& utf8, size_t most, TextKind kind) {
    std::string out;
    size_t count = 0;
    bool space = true;  // none at the start
    for (size_t at = 0; at < utf8.size();) {
        uint32_t c = next(utf8, at);
        if (c == '\r' && at < utf8.size() && utf8[at] == '\n') continue;
        if (c == '\r' || c == '\t' || c == 0x2028 || c == 0x2029 || c == 0x85) c = ' ';
        if (c == '\n' && kind != TextKind::Lines) c = ' ';
        const bool hidden = (c < 0x20 && c != '\n') || (c >= 0x7F && c < 0xA0) || (c & 0xFFFE) == 0xFFFE || c > 0x10FFFF || c == 0xFEFF ||
            (c >= 0xE0000 && c < 0xE1000) || (c >= 0xFDD0 && c < 0xFDF0) || c == 0x202D || c == 0x202E;
        const bool turning = c == 0x061C || (c >= 0x200B && c <= 0x200F) || (c >= 0x202A && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F);
        if (hidden || (turning && kind == TextKind::Name)) continue;
        if (space && (c == ' ' || (c == '\n' && (out.empty() || out.back() == '\n')))) continue;
        if (count == most) {
            append(out, 0x2026);
            break;
        }
        space = c == ' ' || c == '\n';
        append(out, c);
        ++count;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\n')) out.pop_back();
    return out;
}

std::string toast_xml(unsigned key, const std::string& title, const std::string& text, const ToastLook& look) {
    const std::string click = "n" + std::to_string(key);
    std::string xml = "<toast launch=\"" + click + "\"" +
        (look.stay == ToastStay::Alarm ? " scenario=\"alarm\"" : look.stay == ToastStay::Reminder ? " scenario=\"reminder\"" : "") + "><visual><binding template=\"ToastGeneric\"><text>" + escaped(title) + "</text>";
    if (!text.empty()) xml += "<text>" + escaped(text) + "</text>";
    // Windows shows the app's own name and icon above; this line says whose it is.
    xml += "<text placement=\"attribution\">AndroDos</text></binding></visual>";
    const bool own = look.buttons.empty() && look.stay != ToastStay::Popup;
    const auto button = [&](const std::string& label, const std::string& argument) {
        xml += "<action activationType=\"foreground\" content=\"" + escaped(label) + "\" arguments=\"" + argument + "\"/>";
    };
    if (own || !look.buttons.empty()) {
        xml += "<actions>";
        for (size_t i = 0; i < look.buttons.size(); ++i) button(look.buttons[i], "b" + std::to_string(i));
        if (own) button(look.open, click);
        xml += "</actions>";
    }
    if (!look.sound) xml += "<audio silent=\"true\"/>";
    return xml + "</toast>";
}

int toast_button(const std::string& argument) {
    return argument.size() == 2 && argument[0] == 'b' && argument[1] >= '0' && argument[1] <= '9' ? argument[1] - '0' : -1;
}

std::string png_of(const std::string& rgba, unsigned size) {
    const size_t row = size * size_t{4};
    if (size == 0 || size > 256 || rgba.size() != row * size) return {};
    std::string raw;
    for (unsigned y = 0; y < size; ++y) (raw += '\0').append(rgba, y * row, row);
    std::string data = "\x78\x01";
    uint32_t a = 1, b = 0;
    for (const char c : raw) {
        a = (a + static_cast<unsigned char>(c)) % 65521;
        b = (b + a) % 65521;
    }
    for (size_t at = 0; at < raw.size();) {
        const size_t part = std::min<size_t>(raw.size() - at, 65535);
        data += static_cast<char>(at + part == raw.size() ? 1 : 0);
        for (const size_t v : {part, ~part}) { data += static_cast<char>(v); data += static_cast<char>(v >> 8); }
        data.append(raw, at, part);
        at += part;
    }
    big_endian(data, b << 16 | a);
    std::string header;
    big_endian(header, size);
    big_endian(header, size);
    header += std::string("\x08\x06\0\0\0", 5);
    std::string png = "\x89PNG\r\n\x1A\n";
    chunk(png, "IHDR", header);
    chunk(png, "IDAT", data);
    chunk(png, "IEND", {});
    return png;
}

bool NotificationLimit::take(Bucket& bucket, uint64_t now, uint64_t most, uint64_t each) {
    if (!bucket.started) bucket = {most, now, true};
    const uint64_t earned = (now - bucket.since) / each;
    if (earned) {
        bucket.left = std::min(most, bucket.left + earned);
        bucket.since += earned * each;
    }
    if (bucket.left == 0) return false;
    --bucket.left;
    return true;
}

NotificationDecision parse_notification_file(const std::string& text) {
    return text == "notifications=allowed\n" ? NotificationDecision::Allowed : NotificationDecision::Denied;
}

std::string notification_file(NotificationDecision decision) {
    return decision == NotificationDecision::Allowed ? "notifications=allowed\n" : "notifications=denied\n";
}

}  // namespace androdos
