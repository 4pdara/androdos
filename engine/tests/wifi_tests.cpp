// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The Wi-Fi requests, lines and profiles of engine/src/wifi_text.cpp.
#include "../src/wifi_text.h"
#include <cstdio>

using namespace androdos;

namespace {
int failures = 0;
void expect(bool ok, const char* what) {
    if (ok) return;
    ++failures;
    std::printf("wifi: %s\n", what);
}
bool wrong(const std::string& request) {
    WifiWish wish;
    wish.ssid = "kept";
    return !wifi_wish(request, wish) && wish.ssid == "kept";
}
}  // namespace

int main() {
    const auto networks = wifi_test_networks();
    expect(wifi_line(networks[1]) == "4c616d702d31323334 02:00:00:00:00:02 2437 -40 open", "a line");
    expect(wifi_line(networks[4]) == "- 02:00:00:00:00:05 2412 -80 wpa3", "a hidden network");
    const auto rsn = [](std::vector<uint8_t> ways) {
        std::vector<uint8_t> e{0, 1, 'x', 48, 0, 1, 0, 0, 0x0F, 0xAC, 4, 1, 0, 0, 0x0F, 0xAC, 4, static_cast<uint8_t>(ways.size()), 0};
        for (const uint8_t way : ways) e.insert(e.end(), {0, 0x0F, 0xAC, way});
        e[4] = static_cast<uint8_t>(e.size() - 5);
        return e;
    };
    const auto of = [&](std::vector<uint8_t> ways) { const auto e = rsn(ways); return wifi_security(e.data(), e.size(), true); };
    expect(of({2}) == WifiSecurity::Wpa2 && of({2, 8}) == WifiSecurity::Wpa2 && of({8}) == WifiSecurity::Wpa3 && of({1}) == WifiSecurity::Enterprise && of({18}) == WifiSecurity::Open, "WPA2, both, WPA3, 802.1X, OWE");
    const uint8_t wpa[] = {221, 6, 0, 0x50, 0xF2, 1, 1, 0}, wps[] = {221, 4, 0, 0x50, 0xF2, 4};
    expect(wifi_security(wpa, 8, true) == WifiSecurity::Wpa && wifi_security(wps, 6, false) == WifiSecurity::Open && wifi_security(wps, 6, true) == WifiSecurity::Wep && wifi_security(nullptr, 0, false) == WifiSecurity::Open, "WPA, open, WEP");
    const auto all = rsn({2});
    for (size_t size = 0; size < all.size(); ++size) {
        const std::vector<uint8_t> cut(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(size));
        wifi_security(cut.data(), cut.size(), true);  // under the sanitizer: nothing outside is read
    }
    auto lies = all;
    lies[11] = lies[12] = 0xFF;
    expect(wifi_security(lies.data(), lies.size(), true) == WifiSecurity::Enterprise, "a count that is not true");
    WifiWish wish;
    expect(wifi_wish("join prefix 4c616d702d - open -", wish) && wish.ssid == "Lamp-" && !wish.one && wish.name == WifiWish::Name::Prefix, "a prefix");
    expect(wifi_choice(wish, networks) == &networks[1], "the strongest that fits");
    expect(wifi_wish("join exact 4C616D702D39 02:00:00:00:00:03 open -", wish) && wifi_choice(wish, networks) == &networks[2], "one of them");
    expect(wifi_wish("join exact 4c616d702d39 02:00:00:00:00:02 open -", wish) && !wifi_choice(wish, networks), "another's address");
    expect(wifi_wish("join suffix 486f6d65 - wpa3 616e64726f646f732d74657374", wish) && wish.passphrase == "androdos-test" && wifi_choice(wish, networks) == &networks[0], "a suffix, with a passphrase");
    expect(wifi_wish("join any - 02:00:00:00:00:04 wpa2 3132333435363738", wish) && wifi_choice(wish, networks) == &networks[3], "by its address only");
    expect(wifi_wish("join exact 416e64726f446f7320486f6d65 - open -", wish) && !wifi_choice(wish, networks), "an open network of the same name is another one");
    expect(wrong("join") && wrong("join any - - open -") && wrong("join exact - - open -") && wrong("join any 41 - open -") && wrong("join exact 4 - open -") && wrong("join exact 4g - open -"), "names");
    expect(wrong("join exact 41 - wpa2 -") && wrong("join exact 41 - wpa2 31323334353637") && wrong("join exact 41 - open 3132333435363738") && wrong("join exact 41 - wpa2 3132333435363707") &&
               wrong("join exact 41 - wep -") && wrong("join exact 41 - open - -") && wrong("join exact 41 02:00:00:00:00 open -") && wrong("join exact  41 - open -"), "secrets, kinds and spaces");
    expect(wrong("join exact " + std::string(66, '4') + " - open -") && wrong("join exact 41 - wpa2 " + std::string(400, '3')), "too long");
    const std::string open = wifi_profile("Lamp-9", WifiSecurity::Open, "");
    expect(open.find("<hex>4C616D702D39</hex>") != std::string::npos && open.find("<authentication>open</authentication><encryption>none</encryption>") != std::string::npos &&
               open.find("sharedKey") == std::string::npos && open.find("<connectionMode>manual</connectionMode>") != std::string::npos, "the profile of an open network");
    const std::string closed = wifi_profile("a<b", WifiSecurity::Wpa2, "p&<>\"'123");
    expect(closed.find("<keyMaterial>p&amp;&lt;&gt;&quot;&apos;123</keyMaterial>") != std::string::npos && closed.find("a<b") == std::string::npos && closed.find("WPA2PSK") != std::string::npos &&
               closed.find("passPhrase") != std::string::npos, "nothing of the app's becomes markup");
    expect(wifi_profile("a", WifiSecurity::Wpa3, std::string(64, 'a')).find("networkKey") != std::string::npos, "a key instead of a passphrase");
    expect(wifi_shown("Plug \xD7\xA9") == "Plug \xD7\xA9" && wifi_shown("a\nb\xE2\x80\xAE" "c") == "a?b?c" && wifi_shown("\xFF\xC0\x80z") == "???z" && wifi_shown("\xE2\x80") == "??", "the name in the question");
    std::printf("%s\n", failures ? "wifi: FAILED" : "wifi: ok");
    return failures ? 1 : 0;
}
