// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libandroid.so's multinetwork API (android/multinetwork.h): the behaviour of
// frameworks/base/native/android/net.c over netd's client (NetdClient.cpp) and
// its resolver (DnsProxyListener::ResNSendHandler), for an app process whose
// only network is the PC's. As the Java side of this runtime answers
// (art/framework/windows/connectivity/connectivity_host.cpp): NETWORK_UNSPECIFIED and the
// network ConnectivityManager reports (HostNetwork.NET_ID) both mean the PC's network, any
// other network id is one netd does not know (ENONET).
//
// android_res_nsend's raw queries are resolved by Windows' DNS client, on a
// thread of the pool, and the answer is written out as a DNS message again. The
// record types that have a fixed Windows form are carried (A, AAAA, CNAME, NS,
// PTR, SOA, MX, TXT, SRV). HTTPS and SVCB records, whose Windows form depends on
// the version of Windows, are answered as a name that has none: they only offer
// what a client does without (HTTP/3, an encrypted hello), and one that is told
// of a failure may give up the name. A query of any other type is answered
// SERVFAIL, as by a name server that cannot serve it. Negative answers carry no
// SOA record. android.net.DnsResolver asks here too (AndroDosArtVmResolve,
// through art/framework/windows/connectivity/connectivity_host.cpp).
#include "app_native.h"
#include "app_uid.h"
#include "bionic_runtime.hpp"
#include "ndk_symbols.h"
#include <windows.h>
#include <windns.h>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#define SYSV __attribute__((sysv_abi))

namespace {
constexpr int kEPERM=1,kEBADF=9,kENOMEM=12,kEINVAL=22,kENONET=64,kEMSGSIZE=90,kEAFNOSUPPORT=97,kETIMEDOUT=110,kEREMOTEIO=121;
constexpr int kAF_INET=2,kAF_INET6=10,kSOL_SOCKET=1,kSO_DOMAIN=39;
constexpr int64_t kSysRead=0,kSysClose=3,kSysGetsockopt=55;
constexpr uint32_t kHandleMagic=0xcafed00d,kNetId=100;  // HostNetwork.NET_ID
constexpr size_t kMaxQuery=4096;  // netd's command buffer
using NetHandle=uint64_t;

bool netid_of(NetHandle handle,uint32_t& netid) {
    if(handle && static_cast<uint32_t>(handle)!=kHandleMagic)return false;
    netid=static_cast<uint32_t>(handle>>32);return true;
}
int fail(int error){AndroDosAppSetErrno(error);return -1;}
int result_of(int value){return value<0?fail(-value):0;}
// NetdClient's checkSocket: only an IPv4 or IPv6 socket has a network.
int check_socket(int fd) {
    if(fd<0)return -kEBADF;
    int family=0;uint32_t length=sizeof family;
    const int64_t r=adr_bionic::host_syscall(kSysGetsockopt,fd,kSOL_SOCKET,kSO_DOMAIN,reinterpret_cast<int64_t>(&family),reinterpret_cast<int64_t>(&length));
    if(r<0)return static_cast<int>(r);
    return family==kAF_INET || family==kAF_INET6?0:-kEAFNOSUPPORT;
}
int known_network(uint32_t netid){return netid==0 || netid==kNetId?0:-kENONET;}
std::atomic<NetHandle> process_network{0},process_dns{0};

SYSV int net_set_socket(NetHandle network,int fd) {
    uint32_t netid=0;if(!netid_of(network,netid))return fail(kEINVAL);
    const int socket=check_socket(fd);return result_of(socket?socket:known_network(netid));
}
int bind_to(std::atomic<NetHandle>& binding,NetHandle network) {
    uint32_t netid=0;if(!netid_of(network,netid))return fail(kEINVAL);
    if(known_network(netid))return fail(kENONET);
    binding.store(network);return 0;
}
int bound_to(const std::atomic<NetHandle>& binding,NetHandle* network){if(!network)return fail(kEINVAL);*network=binding.load();return 0;}
SYSV int net_set_process(NetHandle network){return bind_to(process_network,network);}
SYSV int net_get_process(NetHandle* network){return bound_to(process_network,network);}
SYSV int net_set_dns(NetHandle network){return bind_to(process_dns,network);}
// netd's "getdnsnetid": the network that a question with no network named goes to, never "none".
SYSV int net_get_dns(NetHandle* network) {
    if(const int failed=bound_to(process_dns,network))return failed;
    if(!*network)*network=process_network.load();
    if(!*network)*network=NetHandle{kNetId}<<32|kHandleMagic;
    return 0;
}
SYSV int net_getaddrinfo(NetHandle network,const char* node,const char* service,const void* hints,void** result) {
    constexpr int kEaiSystem=11;
    uint32_t netid=0;if(!netid_of(network,netid)){fail(kEINVAL);return kEaiSystem;}
    if(known_network(netid))return 7;  // EAI_NODATA: netd resolves nothing for a network it does not know
    if(!result)return 0;  // only the network was asked about: a 32-bit library's own C library goes on (ndk_arm32.inc)
    using GetAddrInfo=int (SYSV*)(const char*,const char*,const void*,uint32_t,uint32_t,void**);
    if(auto call=reinterpret_cast<GetAddrInfo>(AndroDosAppLibcSymbol("android_getaddrinfofornet")))return call(node,service,hints,0,0,result);
    using Plain=int (SYSV*)(const char*,const char*,const void*,void**);
    if(auto call=reinterpret_cast<Plain>(AndroDosAppLibcSymbol("getaddrinfo")))return call(node,service,hints,result);
    return 4;  // EAI_FAIL
}
SYSV int net_tag_socket_uid(int fd,uint32_t,uint32_t uid) {
    if(const int r=check_socket(fd))return r;
    // Another app's UID needs a permission no app has.
    return uid==UINT32_MAX || uid==AndroDosAppUid()?0:-kEPERM;
}
SYSV int net_tag_socket(int fd,uint32_t tag){return net_tag_socket_uid(fd,tag,UINT32_MAX);}
SYSV int net_untag_socket(int fd){return check_socket(fd);}

// ------------------------------------------------------------- DNS messages
constexpr uint8_t kNoError=0,kServFail=2,kNxDomain=3,kRefused=5;
void be16(std::string& out,uint32_t v){out.push_back(static_cast<char>(v>>8));out.push_back(static_cast<char>(v));}
void be32(std::string& out,uint32_t v){be16(out,v>>16);be16(out,v);}
uint16_t get16(const uint8_t* p){return static_cast<uint16_t>(p[0]<<8|p[1]);}
// A name in presentation form ("a\.b.example", "\065") as labels, as ns_name_pton: false when a
// label or the name is too long, or empty.
template<class Char> bool put_name(std::string& out,const Char* text) {
    const size_t start=out.size();
    if(!text)return false;
    if(!text[0] || (text[0]=='.' && !text[1])){out.push_back('\0');return true;}
    std::string label;
    auto flush=[&]{if(label.empty() || label.size()>63)return false;out.push_back(static_cast<char>(label.size()));out+=label;label.clear();return true;};
    for(const Char* p=text;*p;++p) {
        unsigned c=static_cast<unsigned>(static_cast<std::make_unsigned_t<Char>>(*p));
        if(c=='.'){if(!flush())return false;continue;}
        if(c=='\\') {
            c=static_cast<unsigned>(static_cast<std::make_unsigned_t<Char>>(*++p));if(!c)return false;
            if(c>='0' && c<='9') {
                if(p[1]<'0' || p[1]>'9' || p[2]<'0' || p[2]>'9')return false;
                c=(c-'0')*100+static_cast<unsigned>(p[1]-'0')*10+static_cast<unsigned>(p[2]-'0');p+=2;
            }
        }
        if(c>255)return false;
        label.push_back(static_cast<char>(c));
    }
    if(!label.empty() && !flush())return false;
    out.push_back('\0');return out.size()-start<=255;
}
struct Question {uint16_t id=0,flags=0,type=0,type_class=0;size_t end=0;std::wstring name;};
// The first question of a query, or false for what ns_initparse or ns_parserr refuses.
bool parse_query(const std::string& query,Question& q) {
    const auto* p=reinterpret_cast<const uint8_t*>(query.data());const size_t n=query.size();
    if(n<12 || get16(p+4)<1)return false;
    q.id=get16(p);q.flags=get16(p+2);size_t at=12,total=0;
    for(;;) {
        if(at>=n)return false;
        const uint8_t length=p[at++];if(!length)break;
        if(length>63 || at+length>n || (total+=length+1)>254)return false;  // nothing before a question to point to
        if(!q.name.empty())q.name.push_back(L'.');
        for(size_t i=0;i<length;++i) {
            const uint8_t c=p[at+i];
            if(c=='.' || c=='\\')q.name.push_back(L'\\');
            q.name.push_back(static_cast<wchar_t>(c));
        }
        at+=length;
    }
    if(at+4>n)return false;
    if(q.name.empty())q.name=L".";
    q.type=get16(p+at);q.type_class=get16(p+at+2);q.end=at+4;return true;
}
bool put_record_data(std::string& out,const DNS_RECORDW& r) {
    switch(r.wType) {
    case DNS_TYPE_A:out.append(reinterpret_cast<const char*>(&r.Data.A.IpAddress),4);return true;
    case DNS_TYPE_AAAA:out.append(reinterpret_cast<const char*>(&r.Data.AAAA.Ip6Address),16);return true;
    case DNS_TYPE_NS:case DNS_TYPE_CNAME:case DNS_TYPE_PTR:case DNS_TYPE_DNAME:return put_name(out,r.Data.PTR.pNameHost);
    case DNS_TYPE_MX:be16(out,r.Data.MX.wPreference);return put_name(out,r.Data.MX.pNameExchange);
    case DNS_TYPE_SRV:be16(out,r.Data.SRV.wPriority);be16(out,r.Data.SRV.wWeight);be16(out,r.Data.SRV.wPort);return put_name(out,r.Data.SRV.pNameTarget);
    case DNS_TYPE_SOA:
        if(!put_name(out,r.Data.SOA.pNamePrimaryServer) || !put_name(out,r.Data.SOA.pNameAdministrator))return false;
        for(DWORD v:{r.Data.SOA.dwSerialNo,r.Data.SOA.dwRefresh,r.Data.SOA.dwRetry,r.Data.SOA.dwExpire,r.Data.SOA.dwDefaultTtl})be32(out,v);
        return true;
    case DNS_TYPE_TEXT:
        for(DWORD i=0;i<r.Data.TXT.dwStringCount;++i) {
            // Windows gives each string's bytes as UTF-8 decoded text.
            const wchar_t* text=r.Data.TXT.pStringArray[i];const int n=WideCharToMultiByte(CP_UTF8,0,text,-1,nullptr,0,nullptr,nullptr);
            if(n<1 || n>256)return false;
            std::string bytes(static_cast<size_t>(n),'\0');WideCharToMultiByte(CP_UTF8,0,text,-1,bytes.data(),n,nullptr,nullptr);bytes.pop_back();
            out.push_back(static_cast<char>(bytes.size()));out+=bytes;
        }
        return true;
    default:return false;
    }
}
bool carried(uint16_t type) {
    for(uint16_t known:{DNS_TYPE_A,DNS_TYPE_AAAA,DNS_TYPE_NS,DNS_TYPE_CNAME,DNS_TYPE_PTR,DNS_TYPE_MX,DNS_TYPE_SRV,DNS_TYPE_SOA,DNS_TYPE_TEXT})if(type==known)return true;
    return false;
}
struct RecordList {DNS_RECORDW* first=nullptr;~RecordList(){if(first)DnsRecordListFree(reinterpret_cast<PDNS_RECORD>(first),DnsFreeRecordList);}};
// The response message to the query, or -errno.
int resolve_query(const std::string& query,const Question& q,uint32_t flags,std::string& response) {
    constexpr uint32_t kNoCacheLookup=4;  // ANDROID_RESOLV_NO_CACHE_LOOKUP
    constexpr uint16_t kTypeSvcb=64,kTypeHttps=65;
    RecordList list;DNS_STATUS status=DNS_ERROR_RCODE_SERVER_FAILURE;
    const wchar_t* safe=AndroDosArtVmSafeName(q.name.c_str(),q.name.size());
    if(AndroDosArtVmRefusedName(q.name.c_str(),q.name.size()))status=DNS_ERROR_RCODE_NAME_ERROR;
    else if(q.type_class==DNS_CLASS_INTERNET && carried(q.type))
        status=DnsQuery_W(safe?safe:q.name.c_str(),q.type,(flags&kNoCacheLookup?DNS_QUERY_BYPASS_CACHE:DNS_QUERY_STANDARD)|DNS_QUERY_TREAT_AS_FQDN,nullptr,
            reinterpret_cast<PDNS_RECORD*>(&list.first),nullptr);
    else if(q.type_class==DNS_CLASS_INTERNET && (q.type==kTypeSvcb || q.type==kTypeHttps))status=DNS_INFO_NO_RECORDS;
    uint8_t rcode=kServFail;
    switch(status) {
    case ERROR_SUCCESS:case DNS_INFO_NO_RECORDS:rcode=kNoError;break;
    case DNS_ERROR_RCODE_NAME_ERROR:rcode=kNxDomain;break;
    case DNS_ERROR_RCODE_REFUSED:rcode=kRefused;break;
    case ERROR_TIMEOUT:case WSAETIMEDOUT:return -kETIMEDOUT;
    default:break;
    }
    uint16_t answers=0;std::string records;
    if(status==ERROR_SUCCESS && safe) {  // the answers are of another name: say so, as the network's own server would
        std::string data;
        if(!put_name(records,q.name.c_str()) || !put_name(data,safe))return kServFail;
        be16(records,DNS_TYPE_CNAME);be16(records,DNS_CLASS_INTERNET);be32(records,300);be16(records,static_cast<uint32_t>(data.size()));records+=data;++answers;
    }
    if(status==ERROR_SUCCESS)for(const DNS_RECORDW* r=list.first;r;r=r->pNext) {
        if(r->Flags.S.Section!=DnsSectionAnswer)continue;
        std::string record,data;
        if(!put_name(record,r->pName) || !put_record_data(data,*r)){rcode=kServFail;answers=0;records.clear();break;}
        be16(record,r->wType);be16(record,DNS_CLASS_INTERNET);be32(record,r->dwTtl);be16(record,static_cast<uint32_t>(data.size()));
        records+=record+data;++answers;
    }
    be16(response,q.id);be16(response,0x8080u|(q.flags&0x0100u)|rcode);  // QR, RA, the query's RD
    be16(response,1);be16(response,answers);be16(response,0);be16(response,0);
    response.append(query,12,q.end-12);response+=records;return rcode;
}
using Give=std::function<void(const std::string&)>;
struct Pending {std::string query;Question question;uint32_t flags;Give give;};
void CALLBACK resolve_work(PTP_CALLBACK_INSTANCE instance,void* context) {
    std::unique_ptr<Pending> work(static_cast<Pending*>(context));
    CallbackMayRunLong(instance);
    std::string out,response;int rcode=-kENOMEM;
    try{rcode=resolve_query(work->query,work->question,work->flags,response);}catch(const std::bad_alloc&){}
    // netd's answer: the rcode (or -errno), then the message with its length.
    be32(out,static_cast<uint32_t>(rcode));
    if(rcode>=0){be32(out,static_cast<uint32_t>(response.size()));out+=response;}
    static std::atomic<int> logged{0};
    if(logged.fetch_add(1)<16)adr_bionic::log_line("ANDRODOS_BIONIC_DNS resnsend type=%u result=%d",work->question.type,rcode);
    work->give(out);
}
// 0: `give` gets the answer, once, here or on a thread of the pool. -errno: it is not called.
int begin_query(std::string query,uint32_t flags,Give give) {
    // "resnsend NETID FLAGS BASE64" must fit netd's command buffer.
    if((query.size()+2)/3*4+32>kMaxQuery)return -kEMSGSIZE;
    auto work=std::make_unique<Pending>();work->query=std::move(query);work->flags=flags;work->give=std::move(give);
    if(!parse_query(work->query,work->question)){std::string out;be32(out,static_cast<uint32_t>(-kEINVAL));work->give(out);return 0;}
    if(!TrySubmitThreadpoolCallback(resolve_work,work.get(),nullptr))return -kENOMEM;
    work.release();return 0;
}
int send_query(std::string query,uint32_t flags) {
    std::shared_ptr<void> end;const int64_t fd=adr_bionic::open_answer(end);if(fd<0)return static_cast<int>(fd);
    int r=-kENOMEM;
    try{r=begin_query(std::move(query),flags,[end](const std::string& out){adr_bionic::answer(end,out);});}catch(const std::bad_alloc&){}
    if(r<0){adr_bionic::host_syscall(kSysClose,fd);return r;}
    return static_cast<int>(fd);
}
// res_mkquery: one question, recursion wanted, a random id. False: not a name, class or type.
bool make_query(std::string& query,const char* name,int query_class,int type) {
    LARGE_INTEGER counter;QueryPerformanceCounter(&counter);
    static std::atomic<uint32_t> sequence{0};
    be16(query,(static_cast<uint32_t>(counter.QuadPart)*2654435761u>>16)+sequence.fetch_add(40503));
    be16(query,0x0100);be16(query,1);be16(query,0);be16(query,0);be16(query,0);
    if(query_class<0 || query_class>65535 || type<0 || type>65535 || !put_name(query,name))return false;
    be16(query,static_cast<uint32_t>(type));be16(query,static_cast<uint32_t>(query_class));return true;
}
SYSV int res_nsend(NetHandle network,const uint8_t* message,size_t length,uint32_t flags) {
    uint32_t netid=0;if(!netid_of(network,netid) || known_network(netid))return -kENONET;
    if(length>kMaxQuery)return -kEMSGSIZE;
    if(!message)return -kEINVAL;
    try{return send_query(std::string(reinterpret_cast<const char*>(message),length),flags);}catch(const std::bad_alloc&){return -kENOMEM;}
}
SYSV int res_nquery(NetHandle network,const char* name,int query_class,int type,uint32_t flags) {
    uint32_t netid=0;if(!netid_of(network,netid) || known_network(netid))return -kENONET;
    try {
        std::string query;if(!make_query(query,name,query_class,type))return -kEMSGSIZE;
        return send_query(std::move(query),flags);
    } catch(const std::bad_alloc&) {return -kENOMEM;}
}
// Reads all of `size` bytes: 0, or -errno (EREMOTEIO at an early end).
int64_t read_all(int fd,uint8_t* out,size_t size) {
    size_t done=0;
    while(done<size) {
        const int64_t n=adr_bionic::host_syscall(kSysRead,fd,reinterpret_cast<int64_t>(out+done),static_cast<int64_t>(size-done));
        if(n==-4)continue;  // EINTR
        if(n<=0)return n?n:-kEREMOTEIO;
        done+=static_cast<size_t>(n);
    }
    return 0;
}
SYSV int res_nresult(int fd,int* rcode,uint8_t* out,size_t capacity) {
    struct Close {int fd;~Close(){adr_bionic::host_syscall(kSysClose,fd);}} close{fd};
    uint8_t word[4];
    if(const int64_t r=read_all(fd,word,4))return static_cast<int>(r);
    const auto value=static_cast<int32_t>(static_cast<uint32_t>(get16(word))<<16|get16(word+2));
    if(value<0)return value;
    if(rcode)*rcode=value;
    if(read_all(fd,word,4))return -kEREMOTEIO;
    const uint32_t size=static_cast<uint32_t>(get16(word))<<16|get16(word+2);
    if(capacity<size)return -kEMSGSIZE;
    if(const int64_t r=read_all(fd,out,size))return static_cast<int>(r);
    return static_cast<int>(size);
}
SYSV void res_cancel(int fd){adr_bionic::host_syscall(kSysClose,fd);}

const AdrNdkEntry kEntries[]={
    ADR_NDK_ENTRY("android_setsocknetwork",net_set_socket),ADR_NDK_ENTRY("android_setprocnetwork",net_set_process),
    ADR_NDK_ENTRY("android_getprocnetwork",net_get_process),ADR_NDK_ENTRY("android_setprocdns",net_set_dns),
    ADR_NDK_ENTRY("android_getprocdns",net_get_dns),ADR_NDK_ENTRY("android_getaddrinfofornetwork",net_getaddrinfo),
    ADR_NDK_ENTRY("android_tag_socket_with_uid",net_tag_socket_uid),ADR_NDK_ENTRY("android_tag_socket",net_tag_socket),
    ADR_NDK_ENTRY("android_untag_socket",net_untag_socket),ADR_NDK_ENTRY("android_res_nsend",res_nsend),
    ADR_NDK_ENTRY("android_res_nquery",res_nquery),ADR_NDK_ENTRY("android_res_nresult",res_nresult),
    ADR_NDK_ENTRY("android_res_cancel",res_cancel),
};
}

void* AndroDosNdkNetSymbol(const char* name) noexcept {return AdrNdkFind(kEntries,name);}

// The same resolver for android.net.DnsResolver: a DNS message, or (message null) a name with its class and type.
// 0: `give` gets netd's answer (the rcode or -errno, the message's length, the message) once, on any thread; -errno: never.
extern "C" __declspec(dllexport) int AndroDosArtVmResolve(const uint8_t* message,size_t length,const char* name,int query_class,int type,uint32_t flags,
        void (*give)(void*,const char*,size_t),void* context) noexcept {
    if(length>kMaxQuery || !give)return -kEMSGSIZE;
    try {
        std::string query;
        if(message)query.assign(reinterpret_cast<const char*>(message),length);
        else if(!name || !make_query(query,name,query_class,type))return -kEMSGSIZE;
        return begin_query(std::move(query),flags,[give,context](const std::string& out){give(context,out.data(),out.size());});
    } catch(const std::bad_alloc&) {return -kENOMEM;}
}
