// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// One question to a service that knows sites by kind (docs/SITES.md): a DNS message (RFC 1035) as it goes over HTTPS
// (RFC 8484), and what its answer says. Only the answer's verdict is used, not its addresses.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace adr_sites {
enum class Verdict {Open,Refused,Unknown};  // Unknown: not an answer
// For the address of `name` (ASCII, no dot at the end), with the option by which the answer can say why it is refused; empty for no name.
inline std::vector<uint8_t> question(std::string_view name) {
    std::vector<uint8_t> out{0,0,1,0,0,1,0,0,0,0,0,1};  // id 0 (RFC 8484), recursion wanted, one question, one additional record
    if(name.empty() || name.size()>253)return {};
    while(!name.empty()) {
        const size_t end=std::min(name.find('.'),name.size());if(end<1 || end>63)return {};
        out.push_back(static_cast<uint8_t>(end));out.insert(out.end(),name.begin(),name.begin()+static_cast<std::ptrdiff_t>(end));
        name.remove_prefix(std::min(end+1,name.size()));
    }
    for(const int b:{0, 0,1, 0,1, /* OPT */ 0, 0,41, 4,208, 0,0,0,0, 0,0})out.push_back(static_cast<uint8_t>(b));
    return out;
}
inline Verdict answer(const uint8_t* data,size_t size) {
    const auto two=[&](size_t at){return static_cast<uint32_t>(data[at]<<8|data[at+1]);};
    if(!data || size<12 || !(data[2]&0x80))return Verdict::Unknown;
    const uint32_t code=data[3]&15,questions=two(4),answers=two(6),records=answers+two(8)+two(10);
    if(code!=0 && code!=3)return Verdict::Unknown;  // neither an answer nor "no such name"
    size_t at=12;
    const auto skip_name=[&] {
        for(;;) {
            if(at>=size)return false;
            const uint8_t n=data[at];
            if((n&0xc0)==0xc0){at+=2;return at<=size;}
            if(n&0xc0)return false;
            at+=size_t{1}+n;if(!n)return true;
        }
    };
    for(uint32_t i=0;i<questions;++i){if(!skip_name() || size-at<4)return Verdict::Unknown;at+=4;}
    bool refused=false;
    for(uint32_t i=0;i<records;++i) {
        if(!skip_name() || size-at<10)return Verdict::Unknown;
        const uint32_t type=two(at),length=two(at+8);at+=10;if(size-at<length)return Verdict::Unknown;
        static constexpr uint8_t kNowhere[4]={};
        if(type==1 && i<answers && length==4 && std::memcmp(data+at,kNowhere,4)==0)refused=true;
        if(type==41)for(size_t o=at;at+length-o>=4;) {  // options: code, length, content
            const uint32_t option=two(o),bytes=two(o+2);o+=4;if(at+length-o<bytes)return Verdict::Unknown;
            if(option==15 && bytes>=2){const uint32_t why=two(o);if(why>=15 && why<=17)refused=true;}  // RFC 8914: Blocked, Censored, Filtered
            o+=bytes;
        }
        at+=length;
    }
    return refused?Verdict::Refused:Verdict::Open;
}
}
