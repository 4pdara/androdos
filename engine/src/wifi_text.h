// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What wifi.cpp reads and makes, without Windows (tests/wifi_tests.cpp): the
// app's requests, the lines about networks, Windows' profile of a network, and
// the made-up networks of ANDRODOS_WIFI_TEST (art/framework/WIFI-HOST.md).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace androdos {

enum class WifiSecurity { Open, Wep, Wpa, Wpa2, Wpa3, Enterprise };
const char* wifi_security_name(WifiSecurity security);  // open wep wpa wpa2 wpa3 enterprise

struct WifiNetwork {
    std::string ssid;  // the bytes of the name; empty for a hidden network
    uint8_t bssid[6]{};
    unsigned frequency = 0;  // MHz
    int level = -100;        // dBm
    WifiSecurity security = WifiSecurity::Open;
};

// What a network's own announcement says (802.11 information elements, from the air: untrusted), and its privacy bit. One that
// takes both WPA2 and WPA3 is Wpa2.
WifiSecurity wifi_security(const uint8_t* elements, size_t size, bool privacy);

// "<name in hex, or -> <bssid> <MHz> <dBm> <security>".
std::string wifi_line(const WifiNetwork& network);

// "join <exact|prefix|suffix|any> <hex, or -> <bssid, or -> <open|wpa2|wpa3> <passphrase in hex, or ->": the network an app
// describes (WifiNetworkSpecifier). A name is at most 32 bytes, a passphrase 8 to 63 printable ASCII characters or 64
// hexadecimal digits, and only a network that has one is given one.
struct WifiWish {
    enum class Name { Exact, Prefix, Suffix, Any } name = Name::Exact;
    std::string ssid;
    bool one = false;  // bssid counts
    uint8_t bssid[6]{};
    WifiSecurity security = WifiSecurity::Open;
    std::string passphrase;
};
constexpr size_t kLongestWifiRequest = 320;
bool wifi_wish(const std::string& request, WifiWish& wish);
// Whether a network is one the app described; one of "wpa2" may also offer WPA3, and the other way round.
bool wifi_fits(const WifiWish& wish, const WifiNetwork& network);
// The strongest that fits, or nullptr.
const WifiNetwork* wifi_choice(const WifiWish& wish, const std::vector<WifiNetwork>& networks);

// A profile Windows connects to and does not keep (WlanConnect, wlan_connection_mode_temporary_profile), as UTF-8 XML.
std::string wifi_profile(const std::string& ssid, WifiSecurity security, const std::string& passphrase);

// For a question to the user: the name as text, without anything that is not to be seen; invalid UTF-8 as "?".
std::string wifi_shown(const std::string& ssid);

// ANDRODOS_WIFI_TEST=1.
std::vector<WifiNetwork> wifi_test_networks();
bool wifi_test_joins(const WifiNetwork& network, const std::string& passphrase);

}  // namespace androdos
