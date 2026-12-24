// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Whether a host name is that of an ad server (docs/ADS.md).
#pragma once
#include <algorithm>
#include <cstring>
#include <iterator>
#include <string>
#include <string_view>

namespace adr_ads {
#include "ad_names.inc"
template<size_t N> bool listed(const char* const (&names)[N],std::string_view name) {
    const auto at=std::lower_bound(std::begin(names),std::end(names),name,[](const char* a,std::string_view b){return std::string_view(a)<b;});
    return at!=std::end(names) && std::string_view(*at)==name;
}
// The name as the lists write it (ASCII in small letters, no dot at the end), or "" for one that is not in them.
template<class Char> std::string plain(const Char* text,size_t length) {
    if(length && text[length-1]=='.')--length;
    if(length<4 || length>253)return {};
    std::string name(length,'\0');
    for(size_t i=0;i<length;++i) {
        const auto c=text[i];
        if(c>='A' && c<='Z')name[i]=static_cast<char>(c-'A'+'a');
        else if((c>='a' && c<='z') || (c>='0' && c<='9') || c=='-' || c=='.' || c=='_')name[i]=static_cast<char>(c);
        else return {};
    }
    return name;
}
inline bool ad_server(const std::string& name) {
    if(name.empty())return false;
    if(listed(kAdNames,name))return true;
    const std::string_view all(name);
    for(size_t at=0;;) {  // the name itself, then each domain it is in
        if(listed(kAdDomains,all.substr(at)))return true;
        const size_t dot=all.find('.',at);if(dot==std::string_view::npos)return false;
        at=dot+1;
    }
}
}
