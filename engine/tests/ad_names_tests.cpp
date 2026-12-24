// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "../../art/windows/ads/ad_names.hpp"
#include <cstdio>

int main() {
    using namespace adr_ads;
    int wrong = 0;
    const auto is = [&](const char* name, bool ad, const char* kept = "") {
        if (ad_server(plain(name, std::strlen(name)), kept) != ad) { std::printf("wrong: %s\n", name); ++wrong; }
    };
    if (!std::is_sorted(std::begin(kAdDomains), std::end(kAdDomains), [](const char* a, const char* b) { return std::strcmp(a, b) < 0; }) ||
        !std::is_sorted(std::begin(kKeptNames), std::end(kKeptNames), [](const char* a, const char* b) { return std::strcmp(a, b) < 0; })) ++wrong;
    for (const char* name : {"googleads.g.doubleclick.net", "doubleclick.net", "PAGEAD2.GoogleSyndication.com.", "ms.applovin.com", "an.facebook.com",
                             "auction-load.unityads.unity3d.com", "iads.unity3d.com", "sdk.inmobi.com", "a.b.criteo.com"}) is(name, true);
    for (const char* name : {"", ".", "com", "net", "example.com", "notdoubleclick.net", "doubleclick.net.example.com", "graph.facebook.com", "unity3d.com",
                             "cdp.cloud.unity3d.com", "www.google.com", "youtubei.googleapis.com", "i.ytimg.com", "8.8.8.8", "::1", "localhost", "cmp.inmobi.com", "x.cmp.inmobi.com", "live.bigo.sg", "s0.2mdn.net", "imasdk.googleapis.com"}) is(name, false);
    for (const char* name : kAdDomains) is(name, true);
    is("aax.amazon-adsystem.com", true);
    is("aax.amazon-adsystem.com", false, "criteo.com,amazon-adsystem.com");
    is("amazon-adsystem.com", false, "amazon-adsystem.com");
    is("myamazon-adsystem.com", false);
    is("ads.criteo.com", true, "amazon-adsystem.com,,x");
    if (!wrong) std::printf("ok\n");
    return wrong != 0;
}
