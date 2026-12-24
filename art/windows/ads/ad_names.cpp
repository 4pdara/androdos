// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Ads are blocked in this app (run-app --block-ads, docs/ADS.md): the names of ad
// servers are not found, by Java, by native code and by the pages of a WebView.
#include <windows.h>
#include <atomic>
#include <cstdio>
#include "ad_names.hpp"

// 1: the name is an ad server's and the app is not to find it. The log says
// which: a name of the list, so nothing of the user's.
extern "C" __attribute__((visibility("default"))) int AndroDosArtVmAdName(const wchar_t* text,size_t length) noexcept {
    static const bool blocks=[]{wchar_t v[3]{};return GetEnvironmentVariableW(L"ANDRODOS_BLOCK_ADS",v,3)==1 && v[0]==L'1';}();
    if(!blocks || !text)return 0;
    try {
        const std::string name=adr_ads::plain(text,length);
        if(!adr_ads::ad_server(name))return 0;
        static std::atomic<uint32_t> count{0};const uint32_t n=++count;
        if(n<=40 || n%1000==0){std::fprintf(stderr,"ANDRODOS_ADS not-found=%s count=%u\n",name.c_str(),n);std::fflush(stderr);}
        return 1;
    } catch(...) {return 0;}
}
