// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "../../art/windows/ads/ad_names.hpp"
#include <cstdio>

int main() {
    using namespace adr_ads;
    int wrong = 0;
    const auto is = [&](const char* name, bool ad) {
        if (ad_server(plain(name, std::strlen(name))) != ad) { std::printf("wrong: %s\n", name); ++wrong; }
    };
    if (!std::is_sorted(std::begin(kAdNames), std::end(kAdNames), [](const char* a, const char* b) { return std::strcmp(a, b) < 0; }) ||
        !std::is_sorted(std::begin(kAdDomains), std::end(kAdDomains), [](const char* a, const char* b) { return std::strcmp(a, b) < 0; })) ++wrong;
    for (const char* name : {"googleads.g.doubleclick.net", "doubleclick.net", "PAGEAD2.GoogleSyndication.com.", "ms.applovin.com", "an.facebook.com",
                             "auction-load.unityads.unity3d.com", "ads.youtube.com"}) is(name, true);
    for (const char* name : {"", ".", "com", "net", "example.com", "notdoubleclick.net", "doubleclick.net.example.com", "graph.facebook.com", "unity3d.com",
                             "cdp.cloud.unity3d.com", "www.google.com", "youtubei.googleapis.com", "i.ytimg.com", "8.8.8.8", "::1", "localhost"}) is(name, false);
    for (const char* name : kAdNames) is(name, true);
    if (!wrong) std::printf("ok\n");
    return wrong != 0;
}
