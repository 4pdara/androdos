// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The kinds of sites that a user can have blocked (docs/SITES.md), and the file of their names. The names are not
// in it, only a number made of each: scripts/site-lists-generate.py writes it, and the same numbers are made here.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include "../ads/ad_names.hpp"

namespace adr_sites {
// The order is the file's: a new kind goes at the end.
enum Kind : uint32_t {kAdults,kGambling,kDating,kViolence,kDrugs,kFraud,kSects,kCrypto,kAround,kKinds};
inline constexpr const char* kKindNames[kKinds]={"adults","gambling","dating","violence","drugs","fraud","sects","crypto","around"};

inline int kind_of(std::string_view word) {
    for(uint32_t i=0;i<kKinds;++i)if(word==kKindNames[i])return static_cast<int>(i);
    return -1;
}
// "adults,crypto" as bits; a word that is no kind is left out (`valid` says so).
inline uint32_t kinds_of(std::string_view words,bool* valid=nullptr) {
    uint32_t bits=0;if(valid)*valid=!words.empty();
    while(!words.empty()) {
        const size_t end=std::min(words.find(','),words.size());const int kind=kind_of(words.substr(0,end));
        if(kind>=0)bits|=1u<<kind;else if(valid)*valid=false;
        words.remove_prefix(std::min(end+1,words.size()));
    }
    return bits;
}
// FNV-1a of 64 bits, stirred once more so that names that differ at their end differ everywhere.
inline uint64_t number(std::string_view name) {
    uint64_t h=0xcbf29ce484222325ull;
    for(const char c:name){h^=static_cast<unsigned char>(c);h*=0x100000001b3ull;}
    h^=h>>33;h*=0xff51afd7ed558ccdull;h^=h>>33;return h;
}
// The file: "ADSITES1", the number of kinds, how many names each has (32 bits each, in Kind's order), then each
// kind's numbers in rising order. Little-endian, and read as bytes, so no alignment is asked of the memory.
class Lists {
    struct Part {const unsigned char* at=nullptr;uint32_t count=0;} parts_[kKinds];bool good_=false;
    template<class T> static T read(const unsigned char* p){T v;std::memcpy(&v,p,sizeof v);return v;}
public:
    Lists()=default;
    Lists(const void* data,size_t size) {
        const auto* p=static_cast<const unsigned char*>(data);
        if(!p || size<12 || std::memcmp(p,"ADSITES1",8)!=0)return;
        const uint32_t kinds=read<uint32_t>(p+8);if(kinds<1 || kinds>64 || size<12+size_t{kinds}*4)return;
        size_t at=12+size_t{kinds}*4;
        for(uint32_t i=0;i<kinds;++i) {
            const uint32_t count=read<uint32_t>(p+12+i*4);if(count>(size-at)/8)return;
            if(i<kKinds)parts_[i]={p+at,count};
            at+=size_t{count}*8;
        }
        good_=at==size;if(!good_)for(auto& part:parts_)part={};
    }
    bool good() const {return good_;}
    uint32_t count(uint32_t kind) const {return kind<kKinds?parts_[kind].count:0;}
    bool has(uint32_t kind,uint64_t wanted) const {
        const Part& part=parts_[kind];uint32_t low=0,high=part.count;
        while(low<high){const uint32_t mid=low+(high-low)/2;if(read<uint64_t>(part.at+size_t{mid}*8)<wanted)low=mid+1;else high=mid;}
        return low<part.count && read<uint64_t>(part.at+size_t{low}*8)==wanted;
    }
    // The kind among `kinds` that the name, or a domain it is in, belongs to; -1 for none.
    int find(std::string_view name,uint32_t kinds) const {
        if(!good_ || !kinds)return -1;
        for(size_t at=0;;) {
            const std::string_view domain=name.substr(at);const size_t dot=domain.find('.');
            const uint64_t wanted=number(domain);
            for(uint32_t kind=0;kind<kKinds;++kind)if((kinds>>kind&1) && has(kind,wanted))return static_cast<int>(kind);
            if(dot==std::string_view::npos)return -1;
            at+=dot+1;
        }
    }
};
// Whether the name is one of `domains` (with commas between them), or inside one.
inline bool among(std::string_view name,std::string_view domains) {
    while(!domains.empty()) {
        const size_t end=std::min(domains.find(','),domains.size());
        if(end && adr_ads::within(name,domains.substr(0,end)))return true;
        domains.remove_prefix(std::min(end+1,domains.size()));
    }
    return false;
}
// A name that is never asked about anywhere: the PC itself, the home's or the office's own network, an address in numbers.
inline bool own_network(std::string_view name) {
    if(name.find('.')==std::string_view::npos)return true;
    for(const char* end:{"localhost","local","lan","home","internal","intranet","corp","private","home.arpa","in-addr.arpa","ip6.arpa","test","invalid","onion"})if(adr_ads::within(name,end))return true;
    return name.find_first_not_of("0123456789.")==std::string_view::npos;
}
}
