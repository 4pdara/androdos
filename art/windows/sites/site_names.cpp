// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Blocked sites in this app (run-app --block-sites, docs/SITES.md): names of the kinds that the user chose are not found, by
// Java, by native code and by the pages of a WebView. Most kinds are in a file; adults and fraud are asked of Cloudflare, and
// only for a user who turned one of them on. A name that is refused is never written down: the log has the kind and a count.
#include <windows.h>
#include <winhttp.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <unordered_map>
#include "safe_search.hpp"
#include "site_dns.hpp"
#include "site_lists.hpp"
#include "site_names.hpp"
#include "../java/bionic_runtime.hpp"

namespace {
using namespace adr_sites;
constexpr uint32_t kAsked=(1u<<kAdults)|(1u<<kFraud);

std::string setting(const wchar_t* name) {
    std::wstring value(32767,L'\0');const DWORD n=GetEnvironmentVariableW(name,value.data(),static_cast<DWORD>(value.size()));
    std::string out;for(DWORD i=0;i<n && n<value.size();++i)out.push_back(value[i]<128?static_cast<char>(value[i]):'?');
    return out;
}
struct Choice {
    uint32_t kinds=0;bool youtube=false;std::string allowed,refused;Lists lists;
    bool any() const {return kinds!=0 || !refused.empty();}
    Choice() {
        kinds=kinds_of(setting(L"ANDRODOS_BLOCK_SITES"));youtube=setting(L"ANDRODOS_SAFE_YOUTUBE")=="1";
        allowed=setting(L"ANDRODOS_SITES_ALLOWED");refused=setting(L"ANDRODOS_SITES_REFUSED");
        if(!(kinds&~kAsked))return;
        // Mapped for the life of the process: some hundred kilobytes, shared by every app.
        // It lies beside this module (engine/src/sandbox.cpp, stage_art_runtime).
        std::wstring path(32768,L'\0');HMODULE self=nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&own_network),&self);
        path.resize(GetModuleFileNameW(self,path.data(),static_cast<DWORD>(path.size())));path.resize(path.find_last_of(L"\\/")+1);
        HANDLE file=CreateFileW((path+L"sites.bin").c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        LARGE_INTEGER size{};
        if(file!=INVALID_HANDLE_VALUE && GetFileSizeEx(file,&size)) {
            if(HANDLE section=CreateFileMappingW(file,nullptr,PAGE_READONLY,0,0,nullptr)) {
                if(const void* data=MapViewOfFile(section,FILE_MAP_READ,0,0,0))lists=Lists(data,static_cast<size_t>(size.QuadPart));
                CloseHandle(section);
            }
        }
        if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
        std::fprintf(stderr,"ANDRODOS_SITES file=%s\n",lists.good()?"read":"missing");std::fflush(stderr);
    }
};
const Choice& choice(){static const Choice c;return c;}

// WinHTTP, by Windows' own proxy setting, and loaded only when a service is asked. Its own lookup of the service's name
// passes none of the lists here. The connection stays open between questions.
class Service {
    HINTERNET session_=nullptr,connection_=nullptr;
    template<class F> static F* load(const char* name){static HMODULE m=LoadLibraryExW(L"winhttp.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);return m?reinterpret_cast<F*>(reinterpret_cast<void*>(GetProcAddress(m,name))):nullptr;}
public:
    explicit Service(const wchar_t* host) {
        auto open=load<decltype(WinHttpOpen)>("WinHttpOpen");auto connect=load<decltype(WinHttpConnect)>("WinHttpConnect");
        auto times=load<decltype(WinHttpSetTimeouts)>("WinHttpSetTimeouts");auto option=load<decltype(WinHttpSetOption)>("WinHttpSetOption");
        if(!open || !connect || !times || !option)return;
        session_=open(nullptr,WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0);
        if(!session_)session_=open(nullptr,WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0);
        if(!session_)return;
        times(session_,3000,3000,3000,3000);
        DWORD http2=WINHTTP_PROTOCOL_FLAG_HTTP2;option(session_,WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL,&http2,sizeof http2);  // older Windows: HTTP/1.1 does as well
        connection_=connect(session_,host,INTERNET_DEFAULT_HTTPS_PORT,0);
    }
    Verdict ask(const std::string& name) const {
        auto open=load<decltype(WinHttpOpenRequest)>("WinHttpOpenRequest");auto send=load<decltype(WinHttpSendRequest)>("WinHttpSendRequest");
        auto receive=load<decltype(WinHttpReceiveResponse)>("WinHttpReceiveResponse");auto headers=load<decltype(WinHttpQueryHeaders)>("WinHttpQueryHeaders");
        auto read=load<decltype(WinHttpReadData)>("WinHttpReadData");auto close=load<decltype(WinHttpCloseHandle)>("WinHttpCloseHandle");
        if(!connection_ || !open || !send || !receive || !headers || !read || !close)return Verdict::Unknown;
        auto body=question(name);if(body.empty())return Verdict::Open;  // no name that a server could have
        Verdict verdict=Verdict::Unknown;
        for(int attempt=0;attempt<2 && verdict==Verdict::Unknown;++attempt) {  // once more: the open connection may have been closed at the other end
            HINTERNET request=open(connection_,L"POST",L"/dns-query",nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE);
            if(!request)break;
            DWORD status=0,size=sizeof status;
            if(send(request,L"Content-Type: application/dns-message\r\nAccept: application/dns-message\r\n",static_cast<DWORD>(-1),body.data(),static_cast<DWORD>(body.size()),static_cast<DWORD>(body.size()),0) &&
               receive(request,nullptr) && headers(request,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX) && status==200) {
                uint8_t data[4096];DWORD at=0,part=0;
                while(at<sizeof data && read(request,data+at,static_cast<DWORD>(sizeof data)-at,&part) && part)at+=part;
                verdict=answer(data,at);
            }
            close(request);
        }
        return verdict;
    }
};

// Answers are kept for a while, so a page's many requests ask once; "could not be asked" for a moment only.
class Kept {
    struct One {int answer;std::chrono::steady_clock::time_point until;};
    std::mutex lock_;std::unordered_map<std::string,One> all_;
public:
    bool find(const std::string& name,int* answer) {
        std::lock_guard<std::mutex> guard(lock_);const auto at=all_.find(name);
        if(at==all_.end() || at->second.until<std::chrono::steady_clock::now())return false;
        *answer=at->second.answer;return true;
    }
    void put(const std::string& name,int answer) {
        std::lock_guard<std::mutex> guard(lock_);if(all_.size()>=4096)all_.clear();
        all_[name]={answer,std::chrono::steady_clock::now()+(answer==ADR_SITE_NO_ANSWER?std::chrono::seconds(5):std::chrono::seconds(1800))};
    }
};
Kept& kept(){static auto* k=new Kept;return *k;}

int say(const char* kind,int answer) {
    static std::atomic<uint32_t> count{0};const uint32_t n=++count;
    if(n<=40 || (n<1000 && n%10==0) || n%1000==0){std::fprintf(stderr,"ANDRODOS_SITES refused=%s count=%u\n",kind,n);std::fflush(stderr);}
    return answer;
}
}

extern "C" __attribute__((visibility("default"))) int AndroDosArtVmSiteName(const wchar_t* text,size_t length,int wait) noexcept {
    try {
        const Choice& c=choice();if(!c.any() || !text)return ADR_SITE_OPEN;
        const std::string name=adr_ads::plain(text,length);
        if(name.empty() || own_network(name) || among(name,c.allowed))return ADR_SITE_OPEN;
        if(among(name,c.refused))return say("own",ADR_SITE_REFUSED);
        if(c.kinds&~kAsked) {
            if(!c.lists.good())return say("no-file",ADR_SITE_NO_ANSWER);
            const int kind=c.lists.find(name,c.kinds);if(kind>=0)return say(kKindNames[kind],ADR_SITE_REFUSED);
        }
        if(!(c.kinds&kAsked))return ADR_SITE_OPEN;
        int answer=0;
        if(!kept().find(name,&answer)) {
            if(!wait)return ADR_SITE_ASK;
            // The service for families refuses phishing and malware too.
            static const Service* service=new Service(c.kinds>>kAdults&1?L"family.cloudflare-dns.com":L"security.cloudflare-dns.com");
            const Verdict v=service->ask(name);
            answer=v==Verdict::Open?ADR_SITE_OPEN:v==Verdict::Refused?ADR_SITE_REFUSED:ADR_SITE_NO_ANSWER;
            kept().put(name,answer);
        }
        return answer==ADR_SITE_OPEN?answer:say(answer==ADR_SITE_REFUSED?"service":"no-answer",answer);
    } catch(...) {return ADR_SITE_OPEN;}
}
extern "C" __attribute__((visibility("default"))) int AndroDosArtVmRefusedName(const wchar_t* text,size_t length) noexcept {
    return AndroDosArtVmAdName(text,length)!=0 || AndroDosArtVmSiteName(text,length,1)!=ADR_SITE_OPEN;
}
extern "C" __attribute__((visibility("default"))) const wchar_t* AndroDosArtVmSafeName(const wchar_t* text,size_t length) noexcept {
    try {
        const Choice& c=choice();const bool search=c.kinds>>kAdults&1;
        if((!search && !c.youtube) || !text)return nullptr;
        return safe_name(adr_ads::plain(text,length),search,c.youtube);
    } catch(...) {return nullptr;}
}
