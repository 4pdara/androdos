// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Ads are blocked in this app (run-app --block-ads, docs/ADS.md): the names of ad
// servers are not found, by Java, by native code and by the pages of a WebView.
#include <windows.h>
#include <atomic>
#include <cstdio>
#include "ad_names.hpp"

// 1: the name is an ad server's and the app is not to find it. The log says
// which: a name in the list's domains, so nothing of the user's. AndroDos's page of the
// app shows the last count (AdBlocking.LastRun).
extern "C" __attribute__((visibility("default"))) int AndroDosArtVmAdName(const wchar_t* text,size_t length) noexcept {
    static const bool blocks=[]{wchar_t v[3]{};return GetEnvironmentVariableW(L"ANDRODOS_BLOCK_ADS",v,3)==1 && v[0]==L'1';}();
    if(!blocks || !text)return 0;
    try {
        static const std::string kept=[]{
            wchar_t v[512]{};const DWORD n=GetEnvironmentVariableW(L"ANDRODOS_ADS_KEPT",v,512);
            std::string out;for(DWORD i=0;i<n && n<512;++i)out.push_back(v[i]<128?static_cast<char>(v[i]):'?');return out;
        }();
        const std::string name=adr_ads::plain(text,length);
        if(!adr_ads::ad_server(name,kept))return 0;
        static std::atomic<uint32_t> count{0};const uint32_t n=++count;
        if(n<=40 || (n<1000 && n%10==0) || n%1000==0){std::fprintf(stderr,"ANDRODOS_ADS not-found=%s count=%u\n",name.c_str(),n);std::fflush(stderr);}
        return 1;
    } catch(...) {return 0;}
}
