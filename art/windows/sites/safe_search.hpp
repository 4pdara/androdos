// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Safe search by name: each of these companies tells networks to answer its names with another of its own
// (support.google.com/websearch/answer/186669, support.google.com/a/answer/6214622, help.duckduckgo.com, bing.com/account).
#pragma once
#include <string_view>

namespace adr_sites {
// "google.com", "google.co.il", "google.com.br" and the like: Google's search under each country's ending, and nothing longer.
inline bool google_search(std::string_view name) {
    if(name.substr(0,4)=="www.")name.remove_prefix(4);
    if(name.substr(0,7)!="google.")return false;
    name.remove_prefix(7);
    if(name=="com" || name=="cat")return true;
    if(name.substr(0,4)=="com." || name.substr(0,3)=="co.")name.remove_prefix(name.find('.')+1);
    return name.size()==2 && name.find('.')==std::string_view::npos;
}
inline bool youtube(std::string_view name) {
    for(const char* one:{"www.youtube.com","m.youtube.com","youtubei.googleapis.com","youtube.googleapis.com","www.youtube-nocookie.com"})if(name==one)return true;
    return false;
}
// The name to ask in place of `name`, or null.
inline const wchar_t* safe_name(std::string_view name,bool search,bool restricted_youtube) {
    if(restricted_youtube && youtube(name))return L"restrictmoderate.youtube.com";
    if(!search)return nullptr;
    if(google_search(name))return L"forcesafesearch.google.com";
    if(name=="www.bing.com" || name=="bing.com")return L"strict.bing.com";
    if(name=="duckduckgo.com" || name=="www.duckduckgo.com" || name=="start.duckduckgo.com")return L"safe.duckduckgo.com";
    return nullptr;
}
}
