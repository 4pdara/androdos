// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "wifi_text.h"
#include <algorithm>
#include <cstring>

namespace androdos {
namespace {

constexpr const char* kNames[] = {"open", "wep", "wpa", "wpa2", "wpa3", "enterprise"};
constexpr char kDigits[] = "0123456789abcdef";

std::string hex(const std::string& bytes) {
    std::string out;
    for (const char c : bytes) {
        const auto value = static_cast<unsigned char>(c);
        out += kDigits[value >> 4];
        out += kDigits[value & 15];
    }
    return out.empty() ? "-" : out;
}

int digit(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

bool unhex(const std::string& text, std::string& bytes) {
    bytes.clear();
    if (text == "-") return true;
    if (text.empty() || text.size() % 2) return false;
    for (size_t i = 0; i < text.size(); i += 2) {
        const int high = digit(text[i]), low = digit(text[i + 1]);
        if (high < 0 || low < 0) return false;
        bytes += static_cast<char>(high * 16 + low);
    }
    return true;
}

bool address(const std::string& text, uint8_t (&bytes)[6]) {
    if (text.size() != 17) return false;
    for (size_t i = 0; i < 6; ++i) {
        const int high = digit(text[i * 3]), low = digit(text[i * 3 + 1]);
        if (high < 0 || low < 0 || (i < 5 && text[i * 3 + 2] != ':')) return false;
        bytes[i] = static_cast<uint8_t>(high * 16 + low);
    }
    return true;
}

bool passphrase_fits(const std::string& text) {
    if (text.size() == 64) return std::all_of(text.begin(), text.end(), [](char c) { return digit(c) >= 0; });
    return text.size() >= 8 && text.size() <= 63 && std::all_of(text.begin(), text.end(), [](char c) { return c >= 32 && c <= 126; });
}

std::string escaped(const std::string& text) {
    std::string out;
    for (const char c : text) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else if (c == '\'') out += "&apos;";
        else out += c;
    }
    return out;
}

}  // namespace

const char* wifi_security_name(WifiSecurity security) { return kNames[static_cast<size_t>(security)]; }

WifiSecurity wifi_security(const uint8_t* elements, size_t size, bool privacy) {
    bool psk = false, sae = false, owe = false, other = false, rsn = false, wpa = false;
    for (size_t at = 0; at + 2 <= size && elements[at + 1] <= size - at - 2; at += 2u + elements[at + 1]) {
        const uint8_t* body = elements + at + 2;
        const size_t length = elements[at + 1];
        if (elements[at] == 221 && length >= 4 && body[0] == 0x00 && body[1] == 0x50 && body[2] == 0xF2 && body[3] == 0x01) wpa = true;
        if (elements[at] != 48) continue;
        rsn = true;
        // Version, the group cipher, a list of ciphers, a list of ways to prove who one is.
        size_t next = 6;
        if (length < next + 2) continue;
        next += 2u + (body[next] | static_cast<size_t>(body[next + 1]) << 8) * 4;
        if (length < next + 2) continue;
        const size_t count = body[next] | static_cast<size_t>(body[next + 1]) << 8;
        next += 2;
        for (size_t i = 0; i < count && next + 4 <= length; ++i, next += 4) {
            const uint8_t* way = body + next;
            const bool standard = way[0] == 0x00 && way[1] == 0x0F && way[2] == 0xAC;
            if (standard && (way[3] == 2 || way[3] == 4 || way[3] == 6)) psk = true;
            else if (standard && (way[3] == 8 || way[3] == 9 || way[3] == 24 || way[3] == 25)) sae = true;
            else if (standard && way[3] == 18) owe = true;
            else other = true;
        }
    }
    if (rsn) return psk ? WifiSecurity::Wpa2 : sae ? WifiSecurity::Wpa3 : owe && !other ? WifiSecurity::Open : WifiSecurity::Enterprise;
    return wpa ? WifiSecurity::Wpa : privacy ? WifiSecurity::Wep : WifiSecurity::Open;
}

std::string wifi_line(const WifiNetwork& network) {
    std::string bssid;
    for (const uint8_t byte : network.bssid) {
        if (!bssid.empty()) bssid += ':';
        bssid += kDigits[byte >> 4];
        bssid += kDigits[byte & 15];
    }
    return hex(network.ssid) + " " + bssid + " " + std::to_string(network.frequency) + " " + std::to_string(network.level) + " " + wifi_security_name(network.security);
}

bool wifi_wish(const std::string& request, WifiWish& wish) {
    if (request.size() > kLongestWifiRequest || request.compare(0, 5, "join ") != 0) return false;
    std::vector<std::string> parts(1);
    for (size_t i = 5; i < request.size(); ++i) {
        if (request[i] == ' ') parts.emplace_back();
        else parts.back() += request[i];
    }
    if (parts.size() != 5) return false;
    WifiWish made;
    constexpr const char* names[] = {"exact", "prefix", "suffix", "any"};
    const auto name = std::find(std::begin(names), std::end(names), parts[0]);
    if (name == std::end(names)) return false;
    made.name = static_cast<WifiWish::Name>(name - std::begin(names));
    if (!unhex(parts[1], made.ssid) || made.ssid.size() > 32 || (made.name == WifiWish::Name::Any) != made.ssid.empty()) return false;
    made.one = parts[2] != "-";
    if (made.one && !address(parts[2], made.bssid)) return false;
    if (made.name == WifiWish::Name::Any && !made.one) return false;  // it must say something of the network
    if (parts[3] == "open") made.security = WifiSecurity::Open;
    else if (parts[3] == "wpa2") made.security = WifiSecurity::Wpa2;
    else if (parts[3] == "wpa3") made.security = WifiSecurity::Wpa3;
    else return false;
    if (!unhex(parts[4], made.passphrase)) return false;
    if (made.security == WifiSecurity::Open ? !made.passphrase.empty() : !passphrase_fits(made.passphrase)) return false;
    wish = made;
    return true;
}

bool wifi_fits(const WifiWish& wish, const WifiNetwork& network) {
    const auto secret = [](WifiSecurity s) { return s == WifiSecurity::Wpa || s == WifiSecurity::Wpa2 || s == WifiSecurity::Wpa3; };
    if (wish.security == WifiSecurity::Open ? network.security != WifiSecurity::Open : !secret(network.security)) return false;
    if (wish.one && std::memcmp(wish.bssid, network.bssid, 6) != 0) return false;
    const std::string &want = wish.ssid, &have = network.ssid;
    if (have.empty()) return false;
    switch (wish.name) {
    case WifiWish::Name::Exact: return have == want;
    case WifiWish::Name::Prefix: return have.size() >= want.size() && have.compare(0, want.size(), want) == 0;
    case WifiWish::Name::Suffix: return have.size() >= want.size() && have.compare(have.size() - want.size(), want.size(), want) == 0;
    default: return true;
    }
}

const WifiNetwork* wifi_choice(const WifiWish& wish, const std::vector<WifiNetwork>& networks) {
    const WifiNetwork* best = nullptr;
    for (const WifiNetwork& network : networks)
        if (wifi_fits(wish, network) && (!best || network.level > best->level)) best = &network;
    return best;
}

std::string wifi_profile(const std::string& ssid, WifiSecurity security, const std::string& passphrase) {
    std::string name = hex(ssid);
    std::transform(name.begin(), name.end(), name.begin(), [](char c) { return c >= 'a' ? static_cast<char>(c - 32) : c; });
    std::string out = "<?xml version=\"1.0\"?><WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\"><name>AndroDos</name>"
        "<SSIDConfig><SSID><hex>" + name + "</hex></SSID></SSIDConfig><connectionType>ESS</connectionType><connectionMode>manual</connectionMode>"
        "<MSM><security><authEncryption><authentication>";
    const bool open = security == WifiSecurity::Open;
    out += open ? "open" : security == WifiSecurity::Wpa3 ? "WPA3SAE" : security == WifiSecurity::Wpa ? "WPAPSK" : "WPA2PSK";
    out += std::string("</authentication><encryption>") + (open ? "none" : "AES") + "</encryption><useOneX>false</useOneX></authEncryption>";
    if (!open)
        out += std::string("<sharedKey><keyType>") + (passphrase.size() == 64 ? "networkKey" : "passPhrase") + "</keyType><protected>false</protected><keyMaterial>" +
            escaped(passphrase) + "</keyMaterial></sharedKey>";
    return out + "</security></MSM></WLANProfile>";
}

std::string wifi_shown(const std::string& ssid) {
    std::string out;
    for (size_t i = 0; i < ssid.size();) {
        const auto first = static_cast<unsigned char>(ssid[i]);
        const size_t length = first < 0x80 ? 1 : first >= 0xC2 && first < 0xE0 ? 2 : first >= 0xE0 && first < 0xF0 ? 3 : first >= 0xF0 && first < 0xF5 ? 4 : 0;
        bool good = length && i + length <= ssid.size();
        uint32_t code = length == 1 ? first : length ? first & (0x7Fu >> length) : 0;
        for (size_t n = 1; good && n < length; ++n) {
            const auto next = static_cast<unsigned char>(ssid[i + n]);
            good = (next & 0xC0) == 0x80;
            code = code << 6 | (next & 0x3Fu);
        }
        if (good) good = length < 3 || (length == 3 ? code >= 0x800 && (code < 0xD800 || code > 0xDFFF) : code >= 0x10000 && code <= 0x10FFFF);
        // Controls, and marks that would turn the question's own words around.
        const bool hidden = good && (code < 32 || (code >= 0x7F && code < 0xA0) || code == 0x061C || (code >= 0x200B && code <= 0x200F) || (code >= 0x2028 && code <= 0x202E) ||
                                     (code >= 0x2060 && code <= 0x206F) || code == 0xFEFF);
        out += good && !hidden ? ssid.substr(i, length) : "?";
        i += good ? length : 1;
    }
    return out;
}

std::vector<WifiNetwork> wifi_test_networks() {
    return {
        {"AndroDos Home", {2, 0, 0, 0, 0, 1}, 5180, -48, WifiSecurity::Wpa2},
        {"Lamp-1234", {2, 0, 0, 0, 0, 2}, 2437, -40, WifiSecurity::Open},
        {"Lamp-9", {2, 0, 0, 0, 0, 3}, 2412, -70, WifiSecurity::Open},
        {"Plug \xD7\xA9\xD7\xA7\xD7\xA2", {2, 0, 0, 0, 0, 4}, 2462, -55, WifiSecurity::Wpa2},
        {"", {2, 0, 0, 0, 0, 5}, 2412, -80, WifiSecurity::Wpa3},
    };
}

bool wifi_test_joins(const WifiNetwork& network, const std::string& passphrase) {
    return network.security == WifiSecurity::Open || passphrase == "androdos-test";
}

}  // namespace androdos
