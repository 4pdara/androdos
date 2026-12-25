// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Sockets of the hosted libcore service (A7) over Winsock: the libcore.io.Linux
// socket calls IoBridge, PlainSocketImpl and InetAddress use (socket, connect,
// bind, listen, accept, sendto, recvfrom, shutdown, poll, socket options,
// fcntl/ioctl for non-blocking connects and available(), getsockname,
// getpeername, android_getaddrinfo, getnameinfo, inet_pton), the OpenJDK
// socket stream natives (SocketInputStream.socketRead0,
// SocketOutputStream.socketWrite0) and FileDescriptor.isSocket. AF_UNIX
// sockets (LocalSocket's natives, socketpair) are the process's own, shared
// with native code (unix_sockets.h); a socketpair and dup2 over socket numbers
// give PlainSocketImpl its close marker. An end that goes to another process
// in a Binder transaction is joined to it by Windows pipes (AndroDosSendSocket).
//
// Java passes Linux values (OsConstants: AF_INET6 is 10, SOL_SOCKET is 1,
// POLLOUT is 4, ...): each is translated to its Winsock counterpart, and
// Winsock errors come back as Linux errno values in ErrnoException, as on a
// device. Guest descriptors are integers of this table (never raw SOCKETs),
// apart from owned files' numbers. IPv6 sockets are dual-stack, as on Linux
// (IPV6_V6ONLY off), so IPv4 peers appear as IPv4-mapped addresses there.
// Network access itself is the AppContainer's: without the internetClient
// capability Windows refuses the connections.
#include <winsock2.h>
#include <ws2tcpip.h>
#include "windows_path.hpp"
#include <nativehelper/jni_macros.h>
#include <nativehelper/ScopedPrimitiveArray.h>
#include "ScopedBytes.h"
#include "unix_sockets.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

bool AndroDosFileFcntl(jint,jint,jint*,int*);  // owned_files.cpp
void AndroDosCloseDescriptor(jint);
unsigned long AndroDosWindowsInterface(int index,bool v6);  // os_more.cpp: the PC's number of an interface apps see, 0 for none
namespace {
#define ADR_OS_CONSTANT(name,value) constexpr jint k##name=value;
#include "os-constants.inc"
#undef ADR_OS_CONSTANT
// Linux MSG_DONTWAIT and MSG_NOSIGNAL (not in OsConstants).
constexpr jint kLinuxMsgDontWait=0x40,kLinuxMsgNoSignal=0x4000;
// Linux's multicast options (linux/in.h, linux/in6.h; OsConstants has only some).
constexpr jint kLinuxMulticastIf=32,kLinuxMulticastTtl=33,kLinuxMulticastLoop=34,kLinuxMulticastAll=49,kLinuxJoinGroup=42,kLinuxLeaveGroup=45,
    kLinuxMulticast6If=17,kLinuxMulticast6Hops=18,kLinuxMulticast6Loop=19,kLinuxMulticast6All=29;

// A pipe of this process (IOUtil.makePipe): a stream pair, data[i] holds what
// end i reads.
struct Local {
    std::mutex lock;std::condition_variable changed;
    std::string data[2];bool read_shut[2]{},write_shut[2]{},closed[2]{};
    static constexpr size_t kCapacity=262144;
};
// Set at every change of a pipe while a MessageQueue watches descriptors (AndroDosGuestWatchDescriptors), or null.
std::atomic<HANDLE> descriptor_watch{nullptr};
void local_changed(Local& l){l.changed.notify_all();if(const HANDLE event=descriptor_watch.load())SetEvent(event);}
// The runtime's AF_UNIX sockets (bionic_runtime.cpp, in the VM's module), or null.
const AdrUnixSockets* unix_sockets() {
    static const AdrUnixSockets* const table=[]()->const AdrUnixSockets* {
        using Get=const AdrUnixSockets* (*)() noexcept;
        HMODULE vm=GetModuleHandleW(L"AndroDosArtVm.dll");
        auto get=vm?reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(vm,"AndroDosArtVmUnixSockets"))):nullptr;
        const AdrUnixSockets* t=get?get():nullptr;return t && t->version==ADR_UNIX_SOCKETS_VERSION?t:nullptr;
    }();
    return table;
}
// An ad server's name while ads are blocked, or a blocked site's (site_names.hpp, in the VM's module).
bool refused_name(const std::wstring& name) {
    using Ask=int (*)(const wchar_t*,size_t) noexcept;
    static const Ask ask=[]()->Ask {
        HMODULE vm=GetModuleHandleW(L"AndroDosArtVm.dll");
        return vm?reinterpret_cast<Ask>(reinterpret_cast<void*>(GetProcAddress(vm,"AndroDosArtVmRefusedName"))):nullptr;
    }();
    return ask && ask(name.c_str(),name.size())!=0;
}
// The name to look up for `name`: with safe search, a search engine's servers for it (site_names.hpp).
const wchar_t* looked_up(const std::wstring& name) {
    using Ask=const wchar_t* (*)(const wchar_t*,size_t) noexcept;
    static const Ask ask=[]()->Ask {
        HMODULE vm=GetModuleHandleW(L"AndroDosArtVm.dll");
        return vm?reinterpret_cast<Ask>(reinterpret_cast<void*>(GetProcAddress(vm,"AndroDosArtVmSafeName"))):nullptr;
    }();
    const wchar_t* other=ask?ask(name.c_str(),name.size()):nullptr;return other?other:name.c_str();
}
struct Socket {
    std::atomic<SOCKET> handle{INVALID_SOCKET};
    // The Winsock socket of a closed descriptor while calls of other threads still use it.
    std::atomic<SOCKET> closing{INVALID_SOCKET};
    int family=AF_INET;
    std::atomic<bool> nonblocking{false};
    std::shared_ptr<Local> local;int side=0;  // a pipe's ends
    void* unix_end=nullptr;std::atomic<bool> hung_up{false},read_ended{false};  // an AF_UNIX socket of the runtime
    bool in_process() const {return local || unix_end;}
    void close_local() {
        if(unix_end && !hung_up.exchange(true))unix_sockets()->hang_up(unix_end);
        if(!local)return;
        {std::lock_guard<std::mutex> guard(local->lock);local->closed[side]=true;}
        local_changed(*local);
    }
    ~Socket(){for(auto* h:{&handle,&closing}){const SOCKET s=h->exchange(INVALID_SOCKET);if(s!=INVALID_SOCKET)closesocket(s);}close_local();if(unix_end)unix_sockets()->release(unix_end);}
};
std::mutex table_lock;
std::unordered_map<jint,std::shared_ptr<Socket>> table;
// fdsan owner tags belong to descriptor numbers (bionic keeps a tag per fd,
// and dup2 does not move it), not to the socket a number refers to.
std::unordered_map<jint,jlong> owners;
// Apart from owned files' descriptor numbers (which start at 64).
jint next_id=0x40000000;
constexpr size_t kMaxSockets=1024;

int linux_errno(int wsa) {
    switch(wsa) {
    case WSAEWOULDBLOCK:return kEAGAIN;
    case WSAEINPROGRESS:return kEINPROGRESS;
    case WSAEALREADY:return kEALREADY;
    case WSAECONNREFUSED:return kECONNREFUSED;
    case WSAETIMEDOUT:return kETIMEDOUT;
    case WSAENETUNREACH:return kENETUNREACH;
    case WSAEHOSTUNREACH:return kEHOSTUNREACH;
    case WSAECONNRESET:return kECONNRESET;
    case WSAECONNABORTED:return kECONNABORTED;
    case WSAENOTCONN:return kENOTCONN;
    case WSAEISCONN:return kEISCONN;
    case WSAESHUTDOWN:return kEPIPE;
    case WSAEADDRINUSE:return kEADDRINUSE;
    case WSAEADDRNOTAVAIL:return kEADDRNOTAVAIL;
    case WSAEACCES:return kEACCES;
    case WSAEINTR:return kEINTR;
    case WSAEINVAL:return kEINVAL;
    case WSAEAFNOSUPPORT:return kEAFNOSUPPORT;
    case WSAENOTSOCK:return kEBADF;
    case WSAEMSGSIZE:return kEMSGSIZE;
    case WSAENOBUFS:return kENOBUFS;
    case WSAEMFILE:return kEMFILE;
    case WSAENETDOWN:return kENETDOWN;
    case WSAEOPNOTSUPP:return kEOPNOTSUPP;
    case WSAEPROTONOSUPPORT:return kEPROTONOSUPPORT;
    case WSAENOPROTOOPT:return kENOPROTOOPT;
    case WSAEFAULT:return kEINVAL;
    default:return kEIO;
    }
}
void wsa_exception(JNIEnv* env,const char* operation){adr_java::errno_exception(env,operation,linux_errno(WSAGetLastError()));}
// Why a call that may block failed: a close of the descriptor on another thread is EBADF, as libcore's own natives report it.
int failure(const Socket& s){const int error=WSAGetLastError();return s.handle.load()==INVALID_SOCKET?kEBADF:linux_errno(error);}

jint descriptor_of(JNIEnv* env,jobject fd) {
    if(!fd){jniThrowNullPointerException(env,"file descriptor");return -1;}
    auto type=env->GetObjectClass(fd);auto field=env->GetFieldID(type,"descriptor","I");env->DeleteLocalRef(type);
    return field?env->GetIntField(fd,field):-1;
}
std::shared_ptr<Socket> find(jint id) {
    std::lock_guard<std::mutex> guard(table_lock);auto it=table.find(id);return it==table.end()?nullptr:it->second;
}
// The socket of a FileDescriptor, or EBADF.
std::shared_ptr<Socket> lookup(JNIEnv* env,jobject fd,const char* operation,SOCKET& handle) {
    const jint id=descriptor_of(env,fd);if(env->ExceptionCheck())return nullptr;
    auto s=find(id);handle=s?s->handle.load():INVALID_SOCKET;
    if(!s || (handle==INVALID_SOCKET && !s->in_process())){adr_java::errno_exception(env,operation,kEBADF);return nullptr;}
    return s;
}
// Pipe ends: reads wait for data or end of stream, writes go to the
// peer's buffer. Results are byte counts, 0 at end of stream, or -errno.
int local_read(Socket& s,char* data,int count,bool nonblocking,bool peek,jint timeout_ms=0) {
    auto& l=*s.local;const int me=s.side,peer=1-me;
    std::unique_lock<std::mutex> guard(l.lock);
    auto ready=[&]{return l.closed[me] || !l.data[me].empty() || l.read_shut[me] || l.write_shut[peer] || l.closed[peer];};
    if(!ready()) {
        if(nonblocking)return -kEAGAIN;
        if(timeout_ms>0){if(!l.changed.wait_for(guard,std::chrono::milliseconds(timeout_ms),ready))return -kETIMEDOUT;}
        else l.changed.wait(guard,ready);
    }
    if(l.closed[me])return -kEBADF;
    if(l.data[me].empty() || l.read_shut[me])return 0;
    const int n=static_cast<int>(std::min<size_t>(l.data[me].size(),static_cast<size_t>(std::max(count,0))));
    std::memcpy(data,l.data[me].data(),static_cast<size_t>(n));
    if(!peek){l.data[me].erase(0,static_cast<size_t>(n));guard.unlock();local_changed(l);}
    return n;
}
int local_write(Socket& s,const char* data,int count,bool nonblocking) {
    auto& l=*s.local;const int me=s.side,peer=1-me;
    std::unique_lock<std::mutex> guard(l.lock);
    auto ready=[&]{return l.closed[me] || l.write_shut[me] || l.closed[peer] || l.read_shut[peer] || l.data[peer].size()<Local::kCapacity;};
    if(!ready()){if(nonblocking)return -kEAGAIN;l.changed.wait(guard,ready);}
    if(l.closed[me])return -kEBADF;
    if(l.write_shut[me] || l.closed[peer] || l.read_shut[peer])return -kEPIPE;
    const int n=static_cast<int>(std::min<size_t>(Local::kCapacity-l.data[peer].size(),static_cast<size_t>(std::max(count,0))));
    l.data[peer].append(data,static_cast<size_t>(n));guard.unlock();local_changed(l);
    return n;
}
jshort local_events(Socket& s,jshort events) {
    auto& l=*s.local;const int me=s.side,peer=1-me;
    std::lock_guard<std::mutex> guard(l.lock);jshort out=0;
    const bool end=l.read_shut[me] || l.write_shut[peer] || l.closed[peer];
    if((events&kPOLLIN) && (!l.data[me].empty() || end))out|=static_cast<jshort>(kPOLLIN);
    const bool broken=l.write_shut[me] || l.closed[peer] || l.read_shut[peer];
    if((events&kPOLLOUT) && (broken || l.data[peer].size()<Local::kCapacity))out|=static_cast<jshort>(kPOLLOUT);
    if(broken && end)out|=static_cast<jshort>(kPOLLHUP);
    if(l.closed[me])out=static_cast<jshort>(kPOLLNVAL);
    return out;
}
// An in-process end of either kind. A call that a close on another thread ended answers EBADF.
int unix_result(Socket& s,int64_t result){return s.hung_up?-kEBADF:static_cast<int>(result);}
// One that shutdown ended is at the end of the stream, also when the close came before it was back.
int read_result(Socket& s,int64_t result){const int n=unix_result(s,result);return n==-kEBADF && s.read_ended?0:n;}
int end_read(Socket& s,char* data,int count,bool dont_wait,bool peek,jint timeout_ms=0) {
    if(s.local)return local_read(s,data,count,dont_wait || s.nonblocking,peek,timeout_ms);
    return read_result(s,unix_sockets()->receive(s.unix_end,data,static_cast<size_t>(std::max(count,0)),(dont_wait?kLinuxMsgDontWait:0)|(peek?kMSG_PEEK:0),nullptr,0,nullptr,nullptr));
}
int end_write(Socket& s,const char* data,int count,bool dont_wait) {
    if(s.local)return local_write(s,data,count,dont_wait || s.nonblocking);
    return unix_result(s,unix_sockets()->send(s.unix_end,data,static_cast<size_t>(std::max(count,0)),kLinuxMsgNoSignal|(dont_wait?kLinuxMsgDontWait:0),nullptr,0,nullptr));
}
jshort end_events(Socket& s,jshort events) {
    if(s.local)return local_events(s,events);
    if(s.hung_up)return static_cast<jshort>(kPOLLNVAL);
    return static_cast<jshort>(unix_sockets()->events(s.unix_end)&static_cast<uint32_t>((events&0xffff)|kPOLLERR|kPOLLHUP|kPOLLNVAL));
}
int end_shutdown(Socket& s,jint how) {
    if(!s.local) {
        const int n=unix_result(s,unix_sockets()->shutdown(s.unix_end,how));
        if(n>=0 && how!=kSHUT_WR)s.read_ended=true;
        return n;
    }
    {std::lock_guard<std::mutex> guard(s.local->lock);
     if(how!=kSHUT_WR)s.local->read_shut[s.side]=true;
     if(how!=kSHUT_RD)s.local->write_shut[s.side]=true;}
    local_changed(*s.local);return 0;
}
std::shared_ptr<Socket> new_unix_socket(void* end,bool nonblocking) {
    auto s=std::make_shared<Socket>();s->family=AF_UNIX;s->unix_end=end;s->nonblocking=nonblocking;
    if(nonblocking)unix_sockets()->set_nonblocking(end,1);
    return s;
}
// Closes a socket no descriptor number refers to any more (dup2 can make
// several numbers share one): threads blocked on it return.
// Each call holds the socket it works on (find), so the calls still inside it
// are the other references. They are ended first and Winsock's socket is closed
// after the last one left: Windows gives a closed socket's value to the next
// socket or file at once, and a call that comes late would read another
// connection's bytes, or end the process under the sandbox's strict handle
// checks (0xC0000008).
void release_unreferenced(std::shared_ptr<Socket> s) {
    {std::lock_guard<std::mutex> guard(table_lock);for(auto& [id,other]:table)if(other==s)return;}
    const SOCKET handle=s->handle.exchange(INVALID_SOCKET);s->close_local();
    if(handle==INVALID_SOCKET)return;
    s->closing=handle;
    if(s.use_count()>1)shutdown(handle,SD_BOTH);
    // A wait inside Windows that neither ends is ended by closing the socket.
    for(int waited=0;s.use_count()>1 && waited<200;++waited){CancelIoEx(reinterpret_cast<HANDLE>(handle),nullptr);Sleep(1);}
    const SOCKET last=s->closing.exchange(INVALID_SOCKET);if(last!=INVALID_SOCKET)closesocket(last);
}
jobject new_descriptor(JNIEnv* env,std::shared_ptr<Socket> s) {
    auto type=env->FindClass("java/io/FileDescriptor");if(!type)return nullptr;
    auto constructor=env->GetMethodID(type,"<init>","()V");auto field=env->GetFieldID(type,"descriptor","I");
    jobject result=constructor && field?env->NewObject(type,constructor):nullptr;env->DeleteLocalRef(type);if(!result)return nullptr;
    jint id=0;
    {std::lock_guard<std::mutex> guard(table_lock);if(table.size()<kMaxSockets){id=next_id++;table.emplace(id,std::move(s));}}
    if(!id){env->DeleteLocalRef(result);adr_java::errno_exception(env,"socket quota",kEMFILE);return nullptr;}
    env->SetIntField(result,field,id);return result;
}

// InetAddress <-> sockaddr. A socket's family decides the form: an IPv6
// socket takes IPv4 addresses as IPv4-mapped (dual stack), as libcore does.
bool to_sockaddr(JNIEnv* env,jobject address,jint port,int family,sockaddr_storage& ss,int& length) {
    std::memset(&ss,0,sizeof(ss));
    if(!address){jniThrowNullPointerException(env,"address");return false;}
    auto type=env->FindClass("java/net/InetAddress");auto get=env->GetMethodID(type,"getAddress","()[B");env->DeleteLocalRef(type);
    auto bytes=static_cast<jbyteArray>(env->CallObjectMethod(address,get));if(!bytes || env->ExceptionCheck())return false;
    const jsize size=env->GetArrayLength(bytes);unsigned char raw[16]{};
    if(size!=4 && size!=16){env->DeleteLocalRef(bytes);adr_java::errno_exception(env,"address",kEAFNOSUPPORT);return false;}
    env->GetByteArrayRegion(bytes,0,size,reinterpret_cast<jbyte*>(raw));env->DeleteLocalRef(bytes);
    if(family==AF_INET6) {
        auto* in6=reinterpret_cast<sockaddr_in6*>(&ss);in6->sin6_family=AF_INET6;in6->sin6_port=htons(static_cast<u_short>(port));
        if(size==4){in6->sin6_addr.s6_addr[10]=0xff;in6->sin6_addr.s6_addr[11]=0xff;std::memcpy(&in6->sin6_addr.s6_addr[12],raw,4);}
        else {
            std::memcpy(&in6->sin6_addr,raw,16);
            auto inet6=env->FindClass("java/net/Inet6Address");
            if(inet6 && env->IsInstanceOf(address,inet6)) {
                auto scope=env->GetMethodID(inet6,"getScopeId","()I");if(scope)in6->sin6_scope_id=static_cast<ULONG>(env->CallIntMethod(address,scope));
            }
            if(inet6)env->DeleteLocalRef(inet6);
        }
        length=sizeof(sockaddr_in6);
    } else {
        auto* in=reinterpret_cast<sockaddr_in*>(&ss);in->sin_family=AF_INET;in->sin_port=htons(static_cast<u_short>(port));
        if(size==16) {
            static const unsigned char mapped[12]={0,0,0,0,0,0,0,0,0,0,0xff,0xff};
            if(std::memcmp(raw,mapped,12)!=0){adr_java::errno_exception(env,"address",kEAFNOSUPPORT);return false;}
            std::memcpy(&in->sin_addr,raw+12,4);
        } else std::memcpy(&in->sin_addr,raw,4);
        length=sizeof(sockaddr_in);
    }
    return !env->ExceptionCheck();
}
// sockaddr -> InetAddress (IPv4-mapped IPv6 becomes Inet4Address) and port.
jobject to_inet_address(JNIEnv* env,const sockaddr* sa,jint* port) {
    unsigned char raw[16]{};jsize size=0;jint scope=0;
    if(sa->sa_family==AF_INET) {
        auto* in=reinterpret_cast<const sockaddr_in*>(sa);std::memcpy(raw,&in->sin_addr,4);size=4;if(port)*port=ntohs(in->sin_port);
    } else if(sa->sa_family==AF_INET6) {
        auto* in6=reinterpret_cast<const sockaddr_in6*>(sa);if(port)*port=ntohs(in6->sin6_port);
        static const unsigned char mapped[12]={0,0,0,0,0,0,0,0,0,0,0xff,0xff};
        if(std::memcmp(in6->sin6_addr.s6_addr,mapped,12)==0){std::memcpy(raw,in6->sin6_addr.s6_addr+12,4);size=4;}
        else{std::memcpy(raw,in6->sin6_addr.s6_addr,16);size=16;scope=static_cast<jint>(in6->sin6_scope_id);}
    } else {adr_java::errno_exception(env,"address",kEAFNOSUPPORT);return nullptr;}
    auto bytes=env->NewByteArray(size);if(!bytes)return nullptr;
    env->SetByteArrayRegion(bytes,0,size,reinterpret_cast<const jbyte*>(raw));
    auto type=env->FindClass("java/net/InetAddress");
    auto get=env->GetStaticMethodID(type,"getByAddress","(Ljava/lang/String;[BI)Ljava/net/InetAddress;");
    jobject result=get?env->CallStaticObjectMethod(type,get,static_cast<jstring>(nullptr),bytes,scope):nullptr;
    env->DeleteLocalRef(bytes);env->DeleteLocalRef(type);return result;
}
jobject to_socket_address(JNIEnv* env,const sockaddr* sa) {
    jint port=0;auto address=to_inet_address(env,sa,&port);if(!address)return nullptr;
    auto type=env->FindClass("java/net/InetSocketAddress");auto constructor=env->GetMethodID(type,"<init>","(Ljava/net/InetAddress;I)V");
    jobject result=constructor?env->NewObject(type,constructor,address,port):nullptr;
    env->DeleteLocalRef(type);env->DeleteLocalRef(address);return result;
}
// Fills a caller's InetSocketAddress (accept, recvfrom), as libcore does.
void fill_socket_address(JNIEnv* env,jobject target,const sockaddr* sa) {
    if(!target)return;
    jint port=0;auto address=to_inet_address(env,sa,&port);if(!address)return;
    auto type=env->FindClass("java/net/InetSocketAddress");
    auto holder_field=env->GetFieldID(type,"holder","Ljava/net/InetSocketAddress$InetSocketAddressHolder;");env->DeleteLocalRef(type);
    if(!holder_field){env->DeleteLocalRef(address);return;}
    auto holder=env->GetObjectField(target,holder_field);
    if(holder) {
        auto holder_type=env->GetObjectClass(holder);
        auto addr=env->GetFieldID(holder_type,"addr","Ljava/net/InetAddress;");auto port_field=env->GetFieldID(holder_type,"port","I");
        if(addr && port_field){env->SetObjectField(holder,addr,address);env->SetIntField(holder,port_field,port);}
        env->DeleteLocalRef(holder_type);env->DeleteLocalRef(holder);
    }
    env->DeleteLocalRef(address);
}
// A SocketAddress argument: only InetSocketAddress is supported here.
bool socket_address(JNIEnv* env,jobject address,int family,sockaddr_storage& ss,int& length) {
    auto type=env->FindClass("java/net/InetSocketAddress");
    if(!address || !env->IsInstanceOf(address,type)){env->DeleteLocalRef(type);adr_java::errno_exception(env,"socket address",kEAFNOSUPPORT);return false;}
    auto get_address=env->GetMethodID(type,"getAddress","()Ljava/net/InetAddress;");auto get_port=env->GetMethodID(type,"getPort","()I");env->DeleteLocalRef(type);
    auto inet=env->CallObjectMethod(address,get_address);const jint port=env->CallIntMethod(address,get_port);
    const bool okay=to_sockaddr(env,inet,port,family,ss,length);if(inet)env->DeleteLocalRef(inet);return okay;
}

// android.system.UnixSocketAddress <-> struct sockaddr_un, as libcore's natives.
constexpr uint16_t kLinuxAfUnix=1;constexpr jsize kUnixPathMax=108;
bool to_unix_address(JNIEnv* env,jobject address,char (&out)[2+kUnixPathMax],uint32_t& length) {
    auto type=env->FindClass("android/system/UnixSocketAddress");if(!type)return false;
    auto field=address && env->IsInstanceOf(address,type)?env->GetFieldID(type,"sun_path","[B"):nullptr;env->DeleteLocalRef(type);
    if(!field){if(!env->ExceptionCheck())adr_java::errno_exception(env,"socket address",kEAFNOSUPPORT);return false;}
    auto path=static_cast<jbyteArray>(env->GetObjectField(address,field));const jsize size=path?env->GetArrayLength(path):0;
    if(size>kUnixPathMax){jniThrowException(env,"java/lang/IllegalArgumentException","sun_path too long");return false;}
    std::memset(out,0,sizeof out);std::memcpy(out,&kLinuxAfUnix,2);
    if(path){env->GetByteArrayRegion(path,0,size,reinterpret_cast<jbyte*>(out+2));env->DeleteLocalRef(path);}
    length=static_cast<uint32_t>(2+size);return !env->ExceptionCheck();
}
jobject from_unix_address(JNIEnv* env,const char* address,uint32_t length) {
    const jsize size=length>2?static_cast<jsize>(length-2):0;auto path=env->NewByteArray(size);if(!path)return nullptr;
    env->SetByteArrayRegion(path,0,size,reinterpret_cast<const jbyte*>(address+2));
    auto type=env->FindClass("android/system/UnixSocketAddress");auto constructor=type?env->GetMethodID(type,"<init>","([B)V"):nullptr;
    jobject result=constructor?env->NewObject(type,constructor,path):nullptr;
    if(type)env->DeleteLocalRef(type);
    env->DeleteLocalRef(path);return result;
}
// A call on an AF_UNIX socket: its error as ErrnoException, true when it succeeded.
bool unix_done(JNIEnv* env,Socket& s,const char* operation,int64_t result) {
    const int n=unix_result(s,result);if(n>=0)return true;
    adr_java::errno_exception(env,operation,-n);return false;
}
// A pipe's ends have neither names nor options.
bool local_refused(JNIEnv* env,Socket& s,const char* operation,int code) {
    if(!s.local)return false;
    adr_java::errno_exception(env,operation,code);return true;
}

// libcore.io.Linux
bool is_datagram(SOCKET handle) {int type=0,size=sizeof type;return getsockopt(handle,SOL_SOCKET,SO_TYPE,reinterpret_cast<char*>(&type),&size)==0 && type==SOCK_DGRAM;}
// Whether a packet that reached a closed port is told to the socket it came from (WSAECONNRESET, and WSAENETRESET for one
// that ran out of hops): Linux tells a connected socket only. Windows tells every one, in place of the next packet: poll
// then says that there is one, and the read after it waits for ever.
void tell_unreachable(SOCKET handle,bool told) {
    BOOL on=told;DWORD size=0;
    for(const DWORD code:{12u,15u})WSAIoctl(handle,_WSAIOW(IOC_VENDOR,code),&on,sizeof on,nullptr,0,&size,nullptr,nullptr);  // SIO_UDP_CONNRESET, SIO_UDP_NETRESET
}
// DatagramSocket.disconnect(): a socket for packets forgets its peer (Linux: a connect to AF_UNSPEC; Winsock: to the zero address).
bool forget_peer(SOCKET handle,int family) {
    sockaddr_storage none{};none.ss_family=static_cast<ADDRESS_FAMILY>(family);
    if(connect(handle,reinterpret_cast<const sockaddr*>(&none),family==AF_INET6?sizeof(sockaddr_in6):sizeof(sockaddr_in))!=0)return false;
    tell_unreachable(handle,false);return true;
}
jobject Linux_socket(JNIEnv* env,jobject,jint domain,jint type,jint protocol) {
    int family;
    if(domain==kAF_UNIX && unix_sockets()) {
        void* end=protocol==0?unix_sockets()->create(type&~(kSOCK_NONBLOCK|kSOCK_CLOEXEC)):nullptr;
        if(!end){adr_java::errno_exception(env,"socket",kEPROTONOSUPPORT);return nullptr;}
        return new_descriptor(env,new_unix_socket(end,(type&kSOCK_NONBLOCK)!=0));
    }
    if(domain==kAF_INET)family=AF_INET;else if(domain==kAF_INET6)family=AF_INET6;
    else{adr_java::errno_exception(env,"socket",kEAFNOSUPPORT);return nullptr;}
    const bool nonblocking=(type&kSOCK_NONBLOCK)!=0;const jint kind=type&~(kSOCK_NONBLOCK|kSOCK_CLOEXEC);
    int windows_type;
    if(kind==kSOCK_STREAM)windows_type=SOCK_STREAM;else if(kind==kSOCK_DGRAM)windows_type=SOCK_DGRAM;
    else{adr_java::errno_exception(env,"socket",kEPROTONOSUPPORT);return nullptr;}
    SOCKET handle=WSASocketW(family,windows_type,protocol,nullptr,0,WSA_FLAG_OVERLAPPED|WSA_FLAG_NO_HANDLE_INHERIT);
    // Windows without IPv6: libcore asks for an IPv6 socket for every address, and takes an IPv4 one.
    if(handle==INVALID_SOCKET && family==AF_INET6 && WSAGetLastError()==WSAEAFNOSUPPORT)
        handle=WSASocketW(family=AF_INET,windows_type,protocol,nullptr,0,WSA_FLAG_OVERLAPPED|WSA_FLAG_NO_HANDLE_INHERIT);
    if(handle==INVALID_SOCKET){wsa_exception(env,"socket");return nullptr;}
    auto s=std::make_shared<Socket>();s->handle=handle;s->family=family;
    if(family==AF_INET6){DWORD off=0;setsockopt(handle,IPPROTO_IPV6,IPV6_V6ONLY,reinterpret_cast<const char*>(&off),sizeof(off));}
    if(windows_type==SOCK_DGRAM)tell_unreachable(handle,false);
    if(nonblocking){u_long on=1;ioctlsocket(handle,FIONBIO,&on);s->nonblocking=true;}
    return new_descriptor(env,std::move(s));
}
void connect_to(JNIEnv* env,jobject fd,sockaddr_storage ss,int length,SOCKET handle,const std::shared_ptr<Socket>& s) {
    // Linux connects a datagram socket to port 0, which sends nothing: DnsResolver asks so which address a packet to a
    // place would leave from, and whether there is IPv4 or IPv6 at all. Windows refuses port 0: the discard port says the same.
    auto& port=reinterpret_cast<sockaddr_in*>(&ss)->sin_port;  // the same place in sockaddr_in6
    const bool datagram=is_datagram(handle);
    if(!port && datagram)port=htons(9);
    if(connect(handle,reinterpret_cast<const sockaddr*>(&ss),length)==0){if(datagram)tell_unreachable(handle,true);return;}
    const int error=WSAGetLastError(),code=failure(*s);
    // A non-blocking connect is in progress, as Linux reports it.
    if(error==WSAEWOULDBLOCK && s->nonblocking){adr_java::errno_exception(env,"connect",kEINPROGRESS);return;}
    adr_java::errno_exception(env,"connect",code);(void)fd;
}
// An InetAddress of no family (AF_UNSPEC), which PlainDatagramSocketImpl.disconnect0 connects to.
bool no_address(JNIEnv* env,jobject address) {
    auto type=env->FindClass("java/net/InetAddress");auto get=type?env->GetMethodID(type,"getAddress","()[B"):nullptr;env->DeleteLocalRef(type);
    auto bytes=get?env->CallObjectMethod(address,get):nullptr;const bool none=get && !bytes && !env->ExceptionCheck();env->DeleteLocalRef(bytes);
    return none;
}
void Linux_connect(JNIEnv* env,jobject,jobject fd,jobject address,jint port) {
    SOCKET handle;auto s=lookup(env,fd,"connect",handle);if(!s)return;
    if(s->in_process()){adr_java::errno_exception(env,"connect",kEAFNOSUPPORT);return;}
    if(address && no_address(env,address)) {
        if(!is_datagram(handle) || !forget_peer(handle,s->family))adr_java::errno_exception(env,"connect",kEAFNOSUPPORT);
        return;
    }
    sockaddr_storage ss;int length=0;if(!to_sockaddr(env,address,port,s->family,ss,length))return;
    connect_to(env,fd,ss,length,handle,s);
}
void Linux_connectSocketAddress(JNIEnv* env,jobject,jobject fd,jobject address) {
    SOCKET handle;auto s=lookup(env,fd,"connect",handle);if(!s || local_refused(env,*s,"connect",kEINVAL))return;
    if(s->unix_end) {
        char where[2+kUnixPathMax];uint32_t size=0;
        if(to_unix_address(env,address,where,size))unix_done(env,*s,"connect",unix_sockets()->connect(s->unix_end,where,size));
        return;
    }
    sockaddr_storage ss;int length=0;if(!socket_address(env,address,s->family,ss,length))return;
    connect_to(env,fd,ss,length,handle,s);
}
void Linux_bind(JNIEnv* env,jobject,jobject fd,jobject address,jint port) {
    SOCKET handle;auto s=lookup(env,fd,"bind",handle);if(!s)return;
    if(s->in_process()){adr_java::errno_exception(env,"bind",kEAFNOSUPPORT);return;}
    sockaddr_storage ss;int length=0;if(!to_sockaddr(env,address,port,s->family,ss,length))return;
    if(bind(handle,reinterpret_cast<const sockaddr*>(&ss),length)!=0)wsa_exception(env,"bind");
}
void Linux_bindSocketAddress(JNIEnv* env,jobject,jobject fd,jobject address) {
    SOCKET handle;auto s=lookup(env,fd,"bind",handle);if(!s || local_refused(env,*s,"bind",kEINVAL))return;
    if(s->unix_end) {
        char where[2+kUnixPathMax];uint32_t size=0;
        if(to_unix_address(env,address,where,size))unix_done(env,*s,"bind",unix_sockets()->bind(s->unix_end,where,size));
        return;
    }
    sockaddr_storage ss;int length=0;if(!socket_address(env,address,s->family,ss,length))return;
    if(bind(handle,reinterpret_cast<const sockaddr*>(&ss),length)!=0)wsa_exception(env,"bind");
}
void Linux_listen(JNIEnv* env,jobject,jobject fd,jint backlog) {
    SOCKET handle;auto s=lookup(env,fd,"listen",handle);if(!s || local_refused(env,*s,"listen",kEINVAL))return;
    if(s->unix_end){unix_done(env,*s,"listen",unix_sockets()->listen(s->unix_end,backlog));return;}
    if(listen(handle,backlog)!=0)wsa_exception(env,"listen");
}
jobject Linux_accept(JNIEnv* env,jobject,jobject fd,jobject peer) {
    SOCKET handle;auto s=lookup(env,fd,"accept",handle);if(!s || local_refused(env,*s,"accept",kEINVAL))return nullptr;
    if(s->unix_end) {
        void* next=nullptr;const int64_t result=unix_sockets()->accept(s->unix_end,&next);
        std::shared_ptr<Socket> child=next?new_unix_socket(next,false):nullptr;
        if(!unix_done(env,*s,"accept",result) || !child)return nullptr;
        if(peer) {
            char where[2+kUnixPathMax]{};uint32_t size=sizeof where;
            auto type=env->FindClass("android/system/UnixSocketAddress");auto field=type && env->IsInstanceOf(peer,type)?env->GetFieldID(type,"sun_path","[B"):nullptr;
            if(type)env->DeleteLocalRef(type);
            if(field && unix_sockets()->name(child->unix_end,1,where,&size)>=0) {
                const jsize bytes=size>2?static_cast<jsize>(size-2):0;auto path=env->NewByteArray(bytes);if(!path)return nullptr;
                env->SetByteArrayRegion(path,0,bytes,reinterpret_cast<const jbyte*>(where+2));env->SetObjectField(peer,field,path);env->DeleteLocalRef(path);
            }
            if(env->ExceptionCheck())return nullptr;
        }
        return new_descriptor(env,std::move(child));
    }
    sockaddr_storage ss{};int length=sizeof(ss);
    SOCKET accepted=accept(handle,reinterpret_cast<sockaddr*>(&ss),&length);
    if(accepted==INVALID_SOCKET){adr_java::errno_exception(env,"accept",failure(*s));return nullptr;}
    auto child=std::make_shared<Socket>();child->handle=accepted;child->family=s->family;
    // An accepted socket blocks, as on Linux (Windows would inherit FIONBIO).
    u_long off=0;ioctlsocket(accepted,FIONBIO,&off);
    fill_socket_address(env,peer,reinterpret_cast<const sockaddr*>(&ss));if(env->ExceptionCheck())return nullptr;
    return new_descriptor(env,std::move(child));
}
int windows_flags(jint flags) {
    int result=0;
    if(flags&kMSG_OOB)result|=MSG_OOB;
    if(flags&kMSG_PEEK)result|=MSG_PEEK;
    return result;  // MSG_DONTWAIT and MSG_NOSIGNAL have no Winsock flag (no SIGPIPE on Windows)
}
// MSG_DONTWAIT on a blocking socket: a zero-timeout readiness check first.
bool would_block(SOCKET handle,jint flags,short events) {
    if(!(flags&kLinuxMsgDontWait))return false;
    WSAPOLLFD p{handle,events,0};return WSAPoll(&p,1,0)==0;
}
jint send_bytes(JNIEnv* env,jobject fd,jobject buffer,jint offset,jint count,jint flags,const sockaddr_storage* to,int length) {
    SOCKET handle;auto s=lookup(env,fd,"sendto",handle);if(!s)return -1;
    ScopedBytesRO bytes(env,buffer);if(!bytes.get())return -1;
    if(s->in_process()) {
        if(to){adr_java::errno_exception(env,"sendto",kEISCONN);return -1;}
        const int n=end_write(*s,reinterpret_cast<const char*>(bytes.get())+offset,count,(flags&kLinuxMsgDontWait)!=0);
        if(n<0){adr_java::errno_exception(env,"sendto",-n);return -1;}
        return n;
    }
    if(would_block(handle,flags,POLLWRNORM)){adr_java::errno_exception(env,"sendto",kEAGAIN);return -1;}
    const char* data=reinterpret_cast<const char*>(bytes.get())+offset;
    const int sent=to?sendto(handle,data,count,windows_flags(flags),reinterpret_cast<const sockaddr*>(to),length)
                     :send(handle,data,count,windows_flags(flags));
    if(sent==SOCKET_ERROR){adr_java::errno_exception(env,"sendto",failure(*s));return -1;}
    return sent;
}
jint Linux_sendtoBytes(JNIEnv* env,jobject,jobject fd,jobject buffer,jint offset,jint count,jint flags,jobject address,jint port) {
    if(!address)return send_bytes(env,fd,buffer,offset,count,flags,nullptr,0);
    SOCKET handle;auto s=lookup(env,fd,"sendto",handle);if(!s)return -1;
    if(s->in_process()){adr_java::errno_exception(env,"sendto",kEISCONN);return -1;}
    sockaddr_storage ss;int length=0;if(!to_sockaddr(env,address,port,s->family,ss,length))return -1;
    return send_bytes(env,fd,buffer,offset,count,flags,&ss,length);
}
jint Linux_sendtoBytesSocketAddress(JNIEnv* env,jobject,jobject fd,jobject buffer,jint offset,jint count,jint flags,jobject address) {
    if(!address)return send_bytes(env,fd,buffer,offset,count,flags,nullptr,0);
    SOCKET handle;auto s=lookup(env,fd,"sendto",handle);if(!s)return -1;
    if(s->in_process()){adr_java::errno_exception(env,"sendto",kEISCONN);return -1;}
    sockaddr_storage ss;int length=0;if(!socket_address(env,address,s->family,ss,length))return -1;
    return send_bytes(env,fd,buffer,offset,count,flags,&ss,length);
}
bool is_connected(SOCKET handle) {sockaddr_storage peer;int size=sizeof peer;return getpeername(handle,reinterpret_cast<sockaddr*>(&peer),&size)==0;}
jint Linux_recvfromBytes(JNIEnv* env,jobject,jobject fd,jobject buffer,jint offset,jint count,jint flags,jobject source) {
    SOCKET handle;auto s=lookup(env,fd,"recvfrom",handle);if(!s)return -1;
    ScopedBytesRW bytes(env,buffer);if(!bytes.get())return -1;
    if(s->in_process()) {
        const int n=end_read(*s,reinterpret_cast<char*>(bytes.get())+offset,count,(flags&kLinuxMsgDontWait)!=0,(flags&kMSG_PEEK)!=0);
        if(n<0){adr_java::errno_exception(env,"recvfrom",-n);return -1;}
        return n;
    }
    sockaddr_storage ss{};int length=0,received=0;
    char* data=reinterpret_cast<char*>(bytes.get())+offset;
    for(;;) {
        if(would_block(handle,flags,POLLRDNORM)){adr_java::errno_exception(env,"recvfrom",kEAGAIN);return -1;}
        length=sizeof(ss);
        received=source?recvfrom(handle,data,count,windows_flags(flags),reinterpret_cast<sockaddr*>(&ss),&length)
                       :recv(handle,data,count,windows_flags(flags));
        if(received!=SOCKET_ERROR)break;
        const int error=WSAGetLastError();
        if(error==WSAEMSGSIZE){received=count;break;}  // a datagram larger than the buffer: Linux gives the part that fits
        if(error==WSAECONNRESET && is_datagram(handle)) {
            if(!is_connected(handle))continue;  // an earlier packet reached a closed port: Linux tells only a connected socket
            adr_java::errno_exception(env,"recvfrom",kECONNREFUSED);return -1;
        }
        WSASetLastError(error);break;
    }
    if(received==SOCKET_ERROR){adr_java::errno_exception(env,"recvfrom",failure(*s));return -1;}
    if(received==0 && count>0 && s->handle.load()==INVALID_SOCKET){adr_java::errno_exception(env,"recvfrom",kEBADF);return -1;}  // our close, not the peer's
    if(source && length>0)fill_socket_address(env,source,reinterpret_cast<const sockaddr*>(&ss));
    return received;
}
void Linux_shutdown(JNIEnv* env,jobject,jobject fd,jint how) {
    SOCKET handle;auto s=lookup(env,fd,"shutdown",handle);if(!s)return;
    if(s->in_process()){const int n=end_shutdown(*s,how);if(n<0)adr_java::errno_exception(env,"shutdown",-n);return;}
    const int windows=how==kSHUT_RD?SD_RECEIVE:how==kSHUT_WR?SD_SEND:SD_BOTH;
    if(shutdown(handle,windows)!=0)wsa_exception(env,"shutdown");
}
jobject Linux_getsockname(JNIEnv* env,jobject,jobject fd) {
    SOCKET handle;auto s=lookup(env,fd,"getsockname",handle);if(!s)return nullptr;
    if(s->unix_end) {
        char where[2+kUnixPathMax]{};uint32_t size=sizeof where;
        return unix_done(env,*s,"getsockname",unix_sockets()->name(s->unix_end,0,where,&size))?from_unix_address(env,where,size):nullptr;
    }
    sockaddr_storage ss{};int length=sizeof(ss);
    if(getsockname(handle,reinterpret_cast<sockaddr*>(&ss),&length)!=0){wsa_exception(env,"getsockname");return nullptr;}
    return to_socket_address(env,reinterpret_cast<const sockaddr*>(&ss));
}
jobject Linux_getpeername(JNIEnv* env,jobject,jobject fd) {
    SOCKET handle;auto s=lookup(env,fd,"getpeername",handle);if(!s)return nullptr;
    if(s->unix_end) {
        char where[2+kUnixPathMax]{};uint32_t size=sizeof where;
        return unix_done(env,*s,"getpeername",unix_sockets()->name(s->unix_end,1,where,&size))?from_unix_address(env,where,size):nullptr;
    }
    sockaddr_storage ss{};int length=sizeof(ss);
    if(getpeername(handle,reinterpret_cast<sockaddr*>(&ss),&length)!=0){wsa_exception(env,"getpeername");return nullptr;}
    return to_socket_address(env,reinterpret_cast<const sockaddr*>(&ss));
}
// Socket options: Linux level/option values to Winsock ones.
bool windows_option(jint level,jint option,int& out_level,int& out_option) {
    if(level==kSOL_SOCKET) {
        out_level=SOL_SOCKET;
        if(option==kSO_REUSEADDR)out_option=SO_REUSEADDR;else if(option==kSO_KEEPALIVE)out_option=SO_KEEPALIVE;
        else if(option==kSO_RCVBUF)out_option=SO_RCVBUF;else if(option==kSO_SNDBUF)out_option=SO_SNDBUF;
        else if(option==kSO_LINGER)out_option=SO_LINGER;else if(option==kSO_BROADCAST)out_option=SO_BROADCAST;
        else if(option==kSO_OOBINLINE)out_option=SO_OOBINLINE;else if(option==kSO_ERROR)out_option=SO_ERROR;
        else if(option==kSO_TYPE)out_option=SO_TYPE;else if(option==kSO_RCVTIMEO)out_option=SO_RCVTIMEO;
        else if(option==kSO_SNDTIMEO)out_option=SO_SNDTIMEO;else return false;
        return true;
    }
    if(level==kIPPROTO_TCP){out_level=IPPROTO_TCP;if(option==kTCP_NODELAY){out_option=TCP_NODELAY;return true;}return false;}
    if(level==kIPPROTO_IP){out_level=IPPROTO_IP;if(option==kIP_TOS)out_option=IP_TOS;else if(option==kIP_TTL)out_option=IP_TTL;
        else if(option==kLinuxMulticastTtl)out_option=IP_MULTICAST_TTL;else if(option==kLinuxMulticastLoop)out_option=IP_MULTICAST_LOOP;else return false;return true;}
    if(level==kIPPROTO_IPV6) {
        out_level=IPPROTO_IPV6;
        if(option==kIPV6_V6ONLY)out_option=IPV6_V6ONLY;else if(option==kIPV6_UNICAST_HOPS)out_option=IPV6_UNICAST_HOPS;
        else if(option==kIPV6_TCLASS)out_option=IPV6_TCLASS;
        else if(option==kLinuxMulticast6Hops)out_option=IPV6_MULTICAST_HOPS;else if(option==kLinuxMulticast6Loop)out_option=IPV6_MULTICAST_LOOP;else return false;
        return true;
    }
    return false;
}
// Multicast. A socket hears only the groups it joined itself, always, on Windows: what Linux calls IP_MULTICAST_ALL=0, which every
// java.net.DatagramSocket asks for as it opens. Linux's other way, every group that anything on the device joined, there is not.
bool multicast_all(jint level,jint option) {return (level==kIPPROTO_IP && option==kLinuxMulticastAll) || (level==kIPPROTO_IPV6 && option==kLinuxMulticast6All);}
// The interface that multicast leaves by: 0 is the system's choice.
int set_multicast_interface(SOCKET handle,bool v6,jint index) {
    const DWORD own=index?AndroDosWindowsInterface(index,v6):0;
    if(index && !own){WSASetLastError(WSAEADDRNOTAVAIL);return SOCKET_ERROR;}
    const DWORD value=v6?own:htonl(own);  // for IPv4 an address, of which 0.0.0.x is the interface x
    return setsockopt(handle,v6?IPPROTO_IPV6:IPPROTO_IP,v6?IPV6_MULTICAST_IF:IP_MULTICAST_IF,reinterpret_cast<const char*>(&value),sizeof value);
}
jint multicast_interface6(SOCKET handle) {
    DWORD value=0;int size=sizeof value;
    if(getsockopt(handle,IPPROTO_IPV6,IPV6_MULTICAST_IF,reinterpret_cast<char*>(&value),&size)!=0)return -1;
    if(!value)return 0;
    for(const jint index:{1,2})if(AndroDosWindowsInterface(index,true)==value)return index;
    return 0;
}
// Joins or leaves a group on an interface; 0 is the network that apps see, as a phone has one.
int change_group(SOCKET handle,bool join,const sockaddr_storage& group,jint index) {
    const bool v6=group.ss_family==AF_INET6;
    const DWORD own=AndroDosWindowsInterface(index?index:2,v6);
    if(index && !own){WSASetLastError(WSAEADDRNOTAVAIL);return SOCKET_ERROR;}
    GROUP_REQ request{};request.gr_interface=own;request.gr_group=group;
    return setsockopt(handle,v6?IPPROTO_IPV6:IPPROTO_IP,join?MCAST_JOIN_GROUP:MCAST_LEAVE_GROUP,reinterpret_cast<const char*>(&request),sizeof request);
}
jint Linux_getsockoptInt(JNIEnv* env,jobject,jobject fd,jint level,jint option) {
    SOCKET handle;auto s=lookup(env,fd,"getsockopt",handle);if(!s)return 0;
    if(s->unix_end){int32_t v=0;uint32_t size=sizeof v;unix_done(env,*s,"getsockopt",unix_sockets()->get_option(s->unix_end,level,option,&v,&size));return v;}
    // What libcore asks of every accepted connection (BlockGuardOs.isInetSocket): without it no ServerSocket.accept returned.
    if(level==kSOL_SOCKET && option==kSO_DOMAIN)return s->family==AF_INET6?kAF_INET6:kAF_INET;
    if(level==kSOL_SOCKET && option==kSO_PROTOCOL) {
        WSAPROTOCOL_INFOW info{};int size=sizeof info;
        if(getsockopt(handle,SOL_SOCKET,SO_PROTOCOL_INFOW,reinterpret_cast<char*>(&info),&size)!=0){wsa_exception(env,"getsockopt");return 0;}
        return info.iProtocol;
    }
    if(multicast_all(level,option))return 0;
    if(level==kIPPROTO_IPV6 && option==kLinuxMulticast6If){const jint index=multicast_interface6(handle);if(index<0){wsa_exception(env,"getsockopt");return 0;}return index;}
    int wl,wo;if(!windows_option(level,option,wl,wo)){adr_java::errno_exception(env,"getsockopt",kENOPROTOOPT);return 0;}
    int value=0;int length=sizeof(value);
    if(getsockopt(handle,wl,wo,reinterpret_cast<char*>(&value),&length)!=0){wsa_exception(env,"getsockopt");return 0;}
    if(wl==SOL_SOCKET && wo==SO_ERROR)return value?linux_errno(value):0;
    if(wl==SOL_SOCKET && wo==SO_TYPE)return value==SOCK_STREAM?kSOCK_STREAM:value==SOCK_DGRAM?kSOCK_DGRAM:value;
    return value;
}
void Linux_setsockoptInt(JNIEnv* env,jobject,jobject fd,jint level,jint option,jint value) {
    SOCKET handle;auto s=lookup(env,fd,"setsockopt",handle);if(!s)return;
    if(s->unix_end){const int32_t v=value;unix_done(env,*s,"setsockopt",unix_sockets()->set_option(s->unix_end,level,option,&v,sizeof v));return;}
    if(multicast_all(level,option) && value==0)return;
    if(level==kIPPROTO_IPV6 && option==kLinuxMulticast6If){if(set_multicast_interface(handle,true,value)!=0)wsa_exception(env,"setsockopt");return;}
    int wl,wo;if(!windows_option(level,option,wl,wo)){adr_java::errno_exception(env,"setsockopt",kENOPROTOOPT);return;}
    if(setsockopt(handle,wl,wo,reinterpret_cast<const char*>(&value),sizeof(value))!=0)wsa_exception(env,"setsockopt");
}
// The two options that Linux keeps in one byte: how far multicast goes, and whether the PC itself hears it.
void Linux_setsockoptByte(JNIEnv* env,jobject,jobject fd,jint level,jint option,jint value) {
    SOCKET handle;auto s=lookup(env,fd,"setsockopt",handle);if(!s)return;
    if(s->in_process() || level!=kIPPROTO_IP || (option!=kLinuxMulticastTtl && option!=kLinuxMulticastLoop)){adr_java::errno_exception(env,"setsockopt",kENOPROTOOPT);return;}
    const DWORD wide=static_cast<unsigned char>(value);
    if(setsockopt(handle,IPPROTO_IP,option==kLinuxMulticastTtl?IP_MULTICAST_TTL:IP_MULTICAST_LOOP,reinterpret_cast<const char*>(&wide),sizeof wide)!=0)wsa_exception(env,"setsockopt");
}
void Linux_setsockoptIpMreqn(JNIEnv* env,jobject,jobject fd,jint level,jint option,jint index) {
    SOCKET handle;auto s=lookup(env,fd,"setsockopt",handle);if(!s)return;
    if(s->in_process() || level!=kIPPROTO_IP || option!=kLinuxMulticastIf){adr_java::errno_exception(env,"setsockopt",kENOPROTOOPT);return;}
    if(set_multicast_interface(handle,false,index)!=0)wsa_exception(env,"setsockopt");
}
void Linux_setsockoptGroupReq(JNIEnv* env,jobject,jobject fd,jint level,jint option,jobject request) {
    SOCKET handle;auto s=lookup(env,fd,"setsockopt",handle);if(!s)return;
    if(s->in_process() || (level!=kIPPROTO_IP && level!=kIPPROTO_IPV6) || (option!=kLinuxJoinGroup && option!=kLinuxLeaveGroup) || !request) {
        adr_java::errno_exception(env,"setsockopt",kENOPROTOOPT);return;
    }
    auto type=env->GetObjectClass(request);
    auto index=env->GetFieldID(type,"gr_interface","I");auto group=index?env->GetFieldID(type,"gr_group","Ljava/net/InetAddress;"):nullptr;env->DeleteLocalRef(type);
    if(!group)return;
    auto address=env->GetObjectField(request,group);
    sockaddr_storage where;int length=0;
    if(!to_sockaddr(env,address,0,level==kIPPROTO_IP?AF_INET:AF_INET6,where,length))return;
    if(change_group(handle,option==kLinuxJoinGroup,where,env->GetIntField(request,index))!=0)wsa_exception(env,"setsockopt");
}
jobject Linux_getsockoptLinger(JNIEnv* env,jobject,jobject fd,jint level,jint option) {
    SOCKET handle;auto s=lookup(env,fd,"getsockopt",handle);if(!s)return nullptr;
    if(level!=kSOL_SOCKET || option!=kSO_LINGER){adr_java::errno_exception(env,"getsockopt",kENOPROTOOPT);return nullptr;}
    linger l{};int length=sizeof(l);
    if(s->unix_end) {
        int32_t v[2]{};uint32_t size=sizeof v;if(!unix_done(env,*s,"getsockopt",unix_sockets()->get_option(s->unix_end,level,option,v,&size)))return nullptr;
        l.l_onoff=static_cast<u_short>(v[0]);l.l_linger=static_cast<u_short>(v[1]);
    } else if(getsockopt(handle,SOL_SOCKET,SO_LINGER,reinterpret_cast<char*>(&l),&length)!=0){wsa_exception(env,"getsockopt");return nullptr;}
    auto type=env->FindClass("android/system/StructLinger");auto constructor=env->GetMethodID(type,"<init>","(II)V");
    jobject result=constructor?env->NewObject(type,constructor,static_cast<jint>(l.l_onoff),static_cast<jint>(l.l_linger)):nullptr;
    env->DeleteLocalRef(type);return result;
}
void Linux_setsockoptLinger(JNIEnv* env,jobject,jobject fd,jint level,jint option,jobject value) {
    SOCKET handle;auto s=lookup(env,fd,"setsockopt",handle);if(!s)return;
    if(level!=kSOL_SOCKET || option!=kSO_LINGER || !value){adr_java::errno_exception(env,"setsockopt",kENOPROTOOPT);return;}
    auto type=env->GetObjectClass(value);auto on=env->GetFieldID(type,"l_onoff","I");auto seconds=env->GetFieldID(type,"l_linger","I");env->DeleteLocalRef(type);
    if(!on || !seconds)return;
    linger l{static_cast<u_short>(env->GetIntField(value,on)!=0),static_cast<u_short>(env->GetIntField(value,seconds))};
    if(s->unix_end){const int32_t v[2]{l.l_onoff,l.l_linger};unix_done(env,*s,"setsockopt",unix_sockets()->set_option(s->unix_end,level,option,v,sizeof v));return;}
    if(setsockopt(handle,SOL_SOCKET,SO_LINGER,reinterpret_cast<const char*>(&l),sizeof(l))!=0)wsa_exception(env,"setsockopt");
}
// SO_RCVTIMEO/SO_SNDTIMEO: StructTimeval on Linux, milliseconds on Windows.
jobject Linux_getsockoptTimeval(JNIEnv* env,jobject,jobject fd,jint level,jint option) {
    SOCKET handle;auto s=lookup(env,fd,"getsockopt",handle);if(!s)return nullptr;
    int wl,wo;if(level!=kSOL_SOCKET || !windows_option(level,option,wl,wo) || (wo!=SO_RCVTIMEO && wo!=SO_SNDTIMEO)){adr_java::errno_exception(env,"getsockopt",kENOPROTOOPT);return nullptr;}
    DWORD millis=0;int length=sizeof(millis);
    if(s->unix_end) {
        int64_t v[2]{};uint32_t size=sizeof v;if(!unix_done(env,*s,"getsockopt",unix_sockets()->get_option(s->unix_end,level,option,v,&size)))return nullptr;
        millis=static_cast<DWORD>(v[0]*1000+v[1]/1000);
    } else if(getsockopt(handle,wl,wo,reinterpret_cast<char*>(&millis),&length)!=0){wsa_exception(env,"getsockopt");return nullptr;}
    auto type=env->FindClass("android/system/StructTimeval");auto from=env->GetStaticMethodID(type,"fromMillis","(J)Landroid/system/StructTimeval;");
    jobject result=from?env->CallStaticObjectMethod(type,from,static_cast<jlong>(millis)):nullptr;env->DeleteLocalRef(type);return result;
}
void Linux_setsockoptTimeval(JNIEnv* env,jobject,jobject fd,jint level,jint option,jobject value) {
    SOCKET handle;auto s=lookup(env,fd,"setsockopt",handle);if(!s)return;
    int wl,wo;if(level!=kSOL_SOCKET || !value || !windows_option(level,option,wl,wo) || (wo!=SO_RCVTIMEO && wo!=SO_SNDTIMEO)){adr_java::errno_exception(env,"setsockopt",kENOPROTOOPT);return;}
    auto type=env->GetObjectClass(value);auto to=env->GetMethodID(type,"toMillis","()J");env->DeleteLocalRef(type);if(!to)return;
    const DWORD millis=static_cast<DWORD>(env->CallLongMethod(value,to));if(env->ExceptionCheck())return;
    if(s->unix_end){const int64_t v[2]{millis/1000,(millis%1000)*1000};unix_done(env,*s,"setsockopt",unix_sockets()->set_option(s->unix_end,level,option,v,sizeof v));return;}
    if(setsockopt(handle,wl,wo,reinterpret_cast<const char*>(&millis),sizeof(millis))!=0)wsa_exception(env,"setsockopt");
}
// fcntl: the blocking mode (O_NONBLOCK) of a socket; descriptor flags are
// accepted (sockets are never inherited). F_DUPFD gives the socket, or the end
// of a pipe, another number: it closes with the last of them. A file's number
// is answered by owned_files.cpp.
bool file_fcntl(JNIEnv* env,jobject fd,jint cmd,jint* result) {
    const jint id=descriptor_of(env,fd);if(env->ExceptionCheck()){*result=-1;return true;}
    int error=0;if(!AndroDosFileFcntl(id,cmd,result,&error))return false;
    if(error)adr_java::errno_exception(env,"fcntl",error);
    return true;
}
jint Linux_fcntlVoid(JNIEnv* env,jobject,jobject fd,jint cmd) {
    jint file=0;if(file_fcntl(env,fd,cmd,&file))return file;
    SOCKET handle;auto s=lookup(env,fd,"fcntl",handle);if(!s)return -1;
    if(cmd==kF_GETFL)return kO_RDWR|(s->nonblocking?kO_NONBLOCK:0);
    if(cmd==kF_GETFD)return 0;
    adr_java::errno_exception(env,"fcntl",kEINVAL);return -1;
}
jint Linux_fcntlInt(JNIEnv* env,jobject,jobject fd,jint cmd,jint arg) {
    jint file=0;if(file_fcntl(env,fd,cmd,&file))return file;
    SOCKET handle;auto s=lookup(env,fd,"fcntl",handle);if(!s)return -1;
    if(cmd==kF_SETFL) {
        u_long on=(arg&kO_NONBLOCK)?1:0;
        if(s->in_process()){s->nonblocking=on!=0;if(s->unix_end)unix_sockets()->set_nonblocking(s->unix_end,on!=0);return 0;}
        if(ioctlsocket(handle,FIONBIO,&on)!=0){wsa_exception(env,"fcntl");return -1;}
        s->nonblocking=on!=0;return 0;
    }
    if(cmd==kF_GETFL || cmd==kF_GETFD)return Linux_fcntlVoid(env,nullptr,fd,cmd);  // BlockGuardOs asks so before accept
    if(cmd==kF_SETFD)return 0;
    if(cmd==kF_DUPFD || cmd==kF_DUPFD_CLOEXEC) {
        const jint old_id=descriptor_of(env,fd);jint id=0;bool open=false;
        {std::lock_guard<std::mutex> guard(table_lock);
         const auto it=table.find(old_id);open=it!=table.end() && it->second==s;  // not closed meanwhile
         if(open && table.size()<kMaxSockets){id=next_id++;table.emplace(id,s);}}
        if(!id){adr_java::errno_exception(env,"fcntl",open?kEMFILE:kEBADF);return -1;}
        return id;
    }
    adr_java::errno_exception(env,"fcntl",kEINVAL);return -1;
}
jint Linux_ioctlInt(JNIEnv* env,jobject,jobject fd,jint cmd) {
    SOCKET handle;auto s=lookup(env,fd,"ioctl",handle);if(!s)return -1;
    if(cmd!=kFIONREAD){adr_java::errno_exception(env,"ioctl",kEINVAL);return -1;}
    if(s->local){std::lock_guard<std::mutex> guard(s->local->lock);return static_cast<jint>(s->local->data[s->side].size());}
    if(s->unix_end){const int64_t n=unix_sockets()->available(s->unix_end);return unix_done(env,*s,"ioctl",n)?static_cast<jint>(n):-1;}
    u_long available=0;if(ioctlsocket(handle,FIONREAD,&available)!=0){wsa_exception(env,"ioctl");return -1;}
    return static_cast<jint>(available);
}
// poll over StructPollfd[] (sockets of this table; others report POLLNVAL).
jint Linux_poll(JNIEnv* env,jobject,jobjectArray fds,jint timeout) {
    auto type=env->FindClass("android/system/StructPollfd");
    auto fd_field=env->GetFieldID(type,"fd","Ljava/io/FileDescriptor;");auto events_field=env->GetFieldID(type,"events","S");
    auto revents_field=env->GetFieldID(type,"revents","S");env->DeleteLocalRef(type);
    if(!fd_field || !events_field || !revents_field)return -1;
    const jsize count=fds?env->GetArrayLength(fds):0;
    std::vector<WSAPOLLFD> polled;std::vector<jsize> index;std::vector<std::shared_ptr<Socket>> held;
    std::vector<std::pair<jsize,std::pair<std::shared_ptr<Socket>,jshort>>> locals;
    jint invalid=0;
    for(jsize i=0;i<count;++i) {
        auto item=env->GetObjectArrayElement(fds,i);if(!item)continue;
        auto fd=env->GetObjectField(item,fd_field);const jshort events=env->GetShortField(item,events_field);
        auto s=fd?find(descriptor_of(env,fd)):nullptr;SOCKET handle=s?s->handle.load():INVALID_SOCKET;
        if(s && s->in_process()){locals.push_back({i,{s,events}});env->SetShortField(item,revents_field,0);}
        else if(handle==INVALID_SOCKET){env->SetShortField(item,revents_field,static_cast<jshort>(kPOLLNVAL));++invalid;}
        else {
            SHORT wanted=0;
            if(events&kPOLLIN)wanted|=POLLRDNORM;
            if(events&kPOLLPRI)wanted|=POLLRDBAND;
            if(events&kPOLLOUT)wanted|=POLLWRNORM;
            polled.push_back({handle,wanted,0});index.push_back(i);held.push_back(s);
            env->SetShortField(item,revents_field,0);
        }
        if(fd)env->DeleteLocalRef(fd);env->DeleteLocalRef(item);
    }
    if(invalid)return invalid;
    // socketpair ends are checked in slices between Winsock polls.
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(timeout>0?timeout:0);
    int ready=0;
    for(;;) {
        int local_ready=0;
        for(auto& [i,entry]:locals) {
            const jshort out=end_events(*entry.first,entry.second);
            if(out){auto item=env->GetObjectArrayElement(fds,i);env->SetShortField(item,revents_field,out);env->DeleteLocalRef(item);++local_ready;}
        }
        int slice;
        if(local_ready)slice=0;
        else if(locals.empty())slice=timeout;
        else if(timeout<0)slice=20;
        else slice=static_cast<int>(std::clamp<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline-std::chrono::steady_clock::now()).count(),0,20));
        int polled_ready=0;
        if(!polled.empty()) {
            polled_ready=WSAPoll(polled.data(),static_cast<ULONG>(polled.size()),slice);
            if(polled_ready==SOCKET_ERROR){wsa_exception(env,"poll");return -1;}
        } else if(slice>0)Sleep(static_cast<DWORD>(slice));
        if(polled_ready || local_ready || locals.empty() || (timeout>=0 && std::chrono::steady_clock::now()>=deadline)) {
            ready=polled_ready+local_ready;break;
        }
    }
    for(size_t k=0;k<polled.size();++k) {
        const SHORT r=polled[k].revents;jshort out=0;
        if(r&(POLLRDNORM|POLLRDBAND))out|=static_cast<jshort>(kPOLLIN);
        if(r&POLLWRNORM)out|=static_cast<jshort>(kPOLLOUT);
        if(r&POLLERR)out|=static_cast<jshort>(kPOLLERR);
        if(r&POLLHUP)out|=static_cast<jshort>(kPOLLHUP);
        if(r&POLLNVAL)out|=static_cast<jshort>(kPOLLNVAL);
        auto item=env->GetObjectArrayElement(fds,index[k]);env->SetShortField(item,revents_field,out);env->DeleteLocalRef(item);
    }
    return ready;
}
// DNS through the Windows resolver; GaiException carries Linux EAI_* values.
void gai_exception(JNIEnv* env,const char* function,int error) {
    jint code=kEAI_FAIL;
    if(error==WSAHOST_NOT_FOUND || error==EAI_NONAME)code=kEAI_NONAME;
    else if(error==WSATRY_AGAIN || error==EAI_AGAIN)code=kEAI_AGAIN;
    else if(error==WSANO_DATA)code=kEAI_NODATA;
    else if(error==WSAEAFNOSUPPORT || error==EAI_FAMILY)code=kEAI_FAMILY;
    auto type=env->FindClass("android/system/GaiException");if(!type)return;
    auto constructor=env->GetMethodID(type,"<init>","(Ljava/lang/String;I)V");auto name=env->NewStringUTF(function);
    if(constructor && name){auto exception=static_cast<jthrowable>(env->NewObject(type,constructor,name,code));if(exception)env->Throw(exception);}
    env->DeleteLocalRef(type);
}
jobjectArray Linux_android_getaddrinfo(JNIEnv* env,jobject,jstring node,jobject hints,jint) {
    if(!node){jniThrowNullPointerException(env,"node");return nullptr;}
    auto type=env->GetObjectClass(hints);
    auto flags_field=env->GetFieldID(type,"ai_flags","I");auto family_field=env->GetFieldID(type,"ai_family","I");
    auto socktype_field=env->GetFieldID(type,"ai_socktype","I");auto protocol_field=env->GetFieldID(type,"ai_protocol","I");env->DeleteLocalRef(type);
    if(!flags_field || !family_field || !socktype_field || !protocol_field)return nullptr;
    const jint flags=env->GetIntField(hints,flags_field),family=env->GetIntField(hints,family_field),socktype=env->GetIntField(hints,socktype_field);
    ADDRINFOW wanted{};
    if(flags&kAI_ADDRCONFIG)wanted.ai_flags|=AI_ADDRCONFIG;
    if(flags&kAI_NUMERICHOST)wanted.ai_flags|=AI_NUMERICHOST;
    if(flags&kAI_PASSIVE)wanted.ai_flags|=AI_PASSIVE;
    if(flags&kAI_CANONNAME)wanted.ai_flags|=AI_CANONNAME;
    wanted.ai_family=family==kAF_INET?AF_INET:family==kAF_INET6?AF_INET6:AF_UNSPEC;
    wanted.ai_socktype=socktype==kSOCK_STREAM?SOCK_STREAM:socktype==kSOCK_DGRAM?SOCK_DGRAM:0;
    wanted.ai_protocol=env->GetIntField(hints,protocol_field);
    const jchar* chars=env->GetStringChars(node,nullptr);if(!chars)return nullptr;
    std::wstring name(reinterpret_cast<const wchar_t*>(chars),env->GetStringLength(node));env->ReleaseStringChars(node,chars);
    if(refused_name(name)){gai_exception(env,"android_getaddrinfo",WSANO_DATA);return nullptr;}  // "No address associated with hostname", as a phone says
    ADDRINFOW* list=nullptr;
    const int rc=GetAddrInfoW(looked_up(name),nullptr,&wanted,&list);
    if(rc!=0){gai_exception(env,"android_getaddrinfo",rc);return nullptr;}
    std::vector<const sockaddr*> addresses;
    for(auto* ai=list;ai;ai=ai->ai_next)if(ai->ai_family==AF_INET || ai->ai_family==AF_INET6) {
        bool duplicate=false;
        for(auto* seen:addresses)if(seen->sa_family==ai->ai_addr->sa_family &&
            std::memcmp(seen,ai->ai_addr,ai->ai_family==AF_INET?sizeof(sockaddr_in):sizeof(sockaddr_in6))==0)duplicate=true;
        if(!duplicate)addresses.push_back(ai->ai_addr);
    }
    if(addresses.empty()){FreeAddrInfoW(list);gai_exception(env,"android_getaddrinfo",WSAHOST_NOT_FOUND);return nullptr;}
    auto inet=env->FindClass("java/net/InetAddress");
    jobjectArray result=env->NewObjectArray(static_cast<jsize>(addresses.size()),inet,nullptr);env->DeleteLocalRef(inet);
    for(size_t i=0;result && i<addresses.size();++i) {
        auto address=to_inet_address(env,addresses[i],nullptr);if(!address){result=nullptr;break;}
        env->SetObjectArrayElement(result,static_cast<jsize>(i),address);env->DeleteLocalRef(address);
    }
    FreeAddrInfoW(list);return result;
}
// The resolver's message for an EAI_* value (GaiException.getMessage), the
// texts of Android's resolver.
jstring Linux_gai_strerror(JNIEnv* env,jobject,jint error) {
    const char* text="Unknown error";
    if(error==kEAI_AGAIN)text="Temporary failure in name resolution";
    else if(error==kEAI_BADFLAGS)text="Invalid value for ai_flags";
    else if(error==kEAI_FAIL)text="Non-recoverable failure in name resolution";
    else if(error==kEAI_FAMILY)text="ai_family not supported";
    else if(error==kEAI_MEMORY)text="Memory allocation failure";
    else if(error==kEAI_NODATA)text="No address associated with hostname";
    else if(error==kEAI_NONAME)text="hostname nor servname provided, or not known";
    else if(error==kEAI_SERVICE)text="servname not supported for ai_socktype";
    else if(error==kEAI_SOCKTYPE)text="ai_socktype not supported";
    else if(error==kEAI_SYSTEM)text="System error returned in errno";
    else if(error==kEAI_OVERFLOW)text="Argument buffer overflow";
    return env->NewStringUTF(text);
}
jstring Linux_getnameinfo(JNIEnv* env,jobject,jobject address,jint flags) {
    sockaddr_storage ss;int length=0;
    auto inet4=env->FindClass("java/net/Inet4Address");const bool v4=inet4 && env->IsInstanceOf(address,inet4);if(inet4)env->DeleteLocalRef(inet4);
    if(!to_sockaddr(env,address,0,v4?AF_INET:AF_INET6,ss,length))return nullptr;
    int windows=0;if(flags&kNI_NUMERICHOST)windows|=NI_NUMERICHOST;if(flags&kNI_NAMEREQD)windows|=NI_NAMEREQD;
    wchar_t host[NI_MAXHOST]{};
    const int rc=GetNameInfoW(reinterpret_cast<const sockaddr*>(&ss),length,host,NI_MAXHOST,nullptr,0,windows);
    if(rc!=0){gai_exception(env,"getnameinfo",rc);return nullptr;}
    return env->NewString(reinterpret_cast<const jchar*>(host),static_cast<jsize>(wcslen(host)));
}
// inet_pton: a numeric address (Linux family values) or null.
jobject Linux_inet_pton(JNIEnv* env,jobject,jint family,jstring text) {
    if(!text)return nullptr;
    const char* chars=env->GetStringUTFChars(text,nullptr);if(!chars)return nullptr;
    sockaddr_storage ss{};int ok=0;
    if(family==kAF_INET){auto* in=reinterpret_cast<sockaddr_in*>(&ss);in->sin_family=AF_INET;ok=inet_pton(AF_INET,chars,&in->sin_addr);}
    else if(family==kAF_INET6){auto* in6=reinterpret_cast<sockaddr_in6*>(&ss);in6->sin6_family=AF_INET6;ok=inet_pton(AF_INET6,chars,&in6->sin6_addr);}
    env->ReleaseStringUTFChars(text,chars);
    if(ok!=1)return nullptr;
    // libcore keeps an IPv4-mapped IPv6 literal as IPv6 here only when asked
    // for AF_INET6; to_inet_address maps it back, as getaddrinfo results are.
    return to_inet_address(env,reinterpret_cast<const sockaddr*>(&ss),nullptr);
}
// java.net.SocketInputStream / SocketOutputStream (OpenJDK natives).
void socket_exception(JNIEnv* env,const char* type,const char* message) {
    auto c=env->FindClass(type);if(c){env->ThrowNew(c,message);env->DeleteLocalRef(c);}
}
jint SocketInputStream_socketRead0(JNIEnv* env,jobject,jobject fd,jbyteArray data,jint offset,jint length,jint timeout) {
    const jint id=descriptor_of(env,fd);if(env->ExceptionCheck())return -1;
    auto s=find(id);SOCKET handle=s?s->handle.load():INVALID_SOCKET;
    if(s && s->in_process()) {
        if(length<=0)return 0;
        std::vector<char> buffer(static_cast<size_t>(std::min<jint>(length,65536)));
        const int n=end_read(*s,buffer.data(),static_cast<int>(buffer.size()),false,false,timeout);
        if(n==-kETIMEDOUT){socket_exception(env,"java/net/SocketTimeoutException","Read timed out");return -1;}
        if(n<0){socket_exception(env,"java/net/SocketException","Socket closed");return -1;}
        if(n==0)return -1;
        env->SetByteArrayRegion(data,offset,n,reinterpret_cast<const jbyte*>(buffer.data()));
        return n;
    }
    if(handle==INVALID_SOCKET){socket_exception(env,"java/net/SocketException","Socket closed");return -1;}
    if(length<=0)return 0;
    if(timeout>0) {
        WSAPOLLFD p{handle,POLLRDNORM,0};const int ready=WSAPoll(&p,1,timeout);
        if(ready==0){socket_exception(env,"java/net/SocketTimeoutException","Read timed out");return -1;}
        if(ready==SOCKET_ERROR){socket_exception(env,"java/net/SocketException","Socket closed");return -1;}
    }
    std::vector<char> buffer(static_cast<size_t>(std::min<jint>(length,65536)));
    const int received=recv(handle,buffer.data(),static_cast<int>(buffer.size()),0);
    const int error=received==SOCKET_ERROR?WSAGetLastError():0;
    if(received<=0 && s->handle.load()==INVALID_SOCKET){socket_exception(env,"java/net/SocketException","Socket closed");return -1;}
    if(received==0)return -1;
    if(received==SOCKET_ERROR) {
        if(error==WSAECONNRESET || error==WSAECONNABORTED)socket_exception(env,"java/net/SocketException","Connection reset");
        else if(error==WSAETIMEDOUT)socket_exception(env,"java/net/SocketTimeoutException","Read timed out");
        else if(error==WSAENOTSOCK || error==WSAEINTR)socket_exception(env,"java/net/SocketException","Socket closed");
        else socket_exception(env,"java/net/SocketException","Read failed");
        return -1;
    }
    env->SetByteArrayRegion(data,offset,received,reinterpret_cast<const jbyte*>(buffer.data()));
    return received;
}
void SocketOutputStream_socketWrite0(JNIEnv* env,jobject,jobject fd,jbyteArray data,jint offset,jint length) {
    const jint id=descriptor_of(env,fd);if(env->ExceptionCheck())return;
    auto s=find(id);SOCKET handle=s?s->handle.load():INVALID_SOCKET;
    if(!s || (handle==INVALID_SOCKET && !s->in_process())){socket_exception(env,"java/net/SocketException","Socket closed");return;}
    std::vector<char> buffer(static_cast<size_t>(std::max<jint>(length,0)));
    if(length>0)env->GetByteArrayRegion(data,offset,length,reinterpret_cast<jbyte*>(buffer.data()));
    if(s->in_process()) {
        for(size_t done=0;done<buffer.size();) {
            const int n=end_write(*s,buffer.data()+done,static_cast<int>(buffer.size()-done),false);
            if(n<0){socket_exception(env,"java/net/SocketException",n==-kEPIPE?"Broken pipe":"Socket closed");return;}
            done+=static_cast<size_t>(n);
        }
        return;
    }
    for(size_t done=0;done<buffer.size();) {
        const int sent=send(handle,buffer.data()+done,static_cast<int>(buffer.size()-done),0);
        if(sent==SOCKET_ERROR) {
            const int error=WSAGetLastError();
            if(s->handle.load()==INVALID_SOCKET)socket_exception(env,"java/net/SocketException","Socket closed");
            else if(error==WSAECONNRESET || error==WSAECONNABORTED || error==WSAESHUTDOWN)socket_exception(env,"java/net/SocketException","Broken pipe");
            else socket_exception(env,"java/net/SocketException","Write failed");
            return;
        }
        done+=static_cast<size_t>(sent);
    }
}
// socketpair(AF_UNIX): two connected in-process ends.
// PlainSocketImpl closes a socket by dup2-ing such an end over it (the
// "marker" keeps the number valid until every thread is done with it).
void Linux_socketpair(JNIEnv* env,jobject,jint domain,jint type,jint protocol,jobject fd1,jobject fd2) {
    if(domain!=kAF_UNIX){adr_java::errno_exception(env,"socketpair",kEAFNOSUPPORT);return;}
    if(!unix_sockets() || protocol!=0){adr_java::errno_exception(env,"socketpair",kEOPNOTSUPP);return;}
    if(!fd1 || !fd2){jniThrowNullPointerException(env,"file descriptor");return;}
    void* raw[2]{};const int64_t result=unix_sockets()->pair(type&~(kSOCK_NONBLOCK|kSOCK_CLOEXEC),raw);
    if(result<0){adr_java::errno_exception(env,"socketpair",static_cast<int>(-result));return;}
    std::shared_ptr<Socket> ends[2];
    for(int i=0;i<2;++i)ends[i]=new_unix_socket(raw[i],(type&kSOCK_NONBLOCK)!=0);
    jint ids[2]{};
    {std::lock_guard<std::mutex> guard(table_lock);
     if(table.size()+2>kMaxSockets){adr_java::errno_exception(env,"socketpair",kEMFILE);return;}
     for(int i=0;i<2;++i){ids[i]=next_id++;table.emplace(ids[i],ends[i]);}}
    auto type_class=env->GetObjectClass(fd1);auto field=env->GetFieldID(type_class,"descriptor","I");env->DeleteLocalRef(type_class);
    if(!field)return;
    env->SetIntField(fd1,field,ids[0]);env->SetIntField(fd2,field,ids[1]);
}
// dup2 for socket numbers: newFd then refers to oldFd's socket. The socket
// newFd referred to is closed once no number refers to it (threads blocked
// on it return). newFd keeps its fdsan tag, as on bionic.
jobject Linux_dup2(JNIEnv* env,jobject,jobject old_fd,jint new_fd) {
    const jint old_id=descriptor_of(env,old_fd);if(env->ExceptionCheck())return nullptr;
    auto s=find(old_id);
    if(!s || new_fd<0x40000000){adr_java::errno_exception(env,"dup2",kEBADF);return nullptr;}
    std::shared_ptr<Socket> replaced;
    {std::lock_guard<std::mutex> guard(table_lock);
     auto it=table.find(new_fd);
     if(it==table.end() && table.size()>=kMaxSockets){adr_java::errno_exception(env,"dup2",kEMFILE);return nullptr;}
     if(it!=table.end()){replaced=it->second;it->second=s;}else table.emplace(new_fd,s);}
    if(replaced && replaced!=s)release_unreferenced(std::move(replaced));
    auto type=env->FindClass("java/io/FileDescriptor");if(!type)return nullptr;
    auto constructor=env->GetMethodID(type,"<init>","()V");auto field=env->GetFieldID(type,"descriptor","I");
    jobject result=constructor && field?env->NewObject(type,constructor):nullptr;env->DeleteLocalRef(type);
    if(result)env->SetIntField(result,field,new_fd);
    return result;
}
jboolean FileDescriptor_isSocket(JNIEnv*,jclass,jint descriptor){return find(descriptor)?JNI_TRUE:JNI_FALSE;}

// ------------------------------------------------------------------ sun.nio.ch
// The NIO natives of ojluni (Net.c, IOUtil.c's pipe and blocking natives,
// PollArrayWrapper.c, SocketChannelImpl.c, ServerSocketChannelImpl.c,
// DatagramChannelImpl.c, DatagramDispatcher.c; OnLoad.cpp registers none of
// them on Windows) over this table, with the original's results: byte
// counts, IOStatus values (EOF -1, UNAVAILABLE -2, INTERRUPTED -3, THROWN
// -5) and its exceptions (Net.c's handleSocketError). A pipe (IOUtil.makePipe:
// Pipe.open, the poll selector's wakeup pipe) is an in-process stream pair of
// this table, read at one end and written at the other. Mindustry's Arc
// networking opens selectors at start (matrix run 49369399500).
constexpr jint kIosEof=-1,kIosUnavailable=-2,kIosInterrupted=-3,kIosThrown=-5;
// Bytes moved (0: end of stream for a read), or -errno.
int transfer(Socket& s,SOCKET handle,char* data,int count,bool write,bool datagram=false) {
    if(s.in_process())return write?end_write(s,data,count,false):end_read(s,data,count,false,false);
    const int n=write?send(handle,data,count,0):recv(handle,data,count,0);
    if(n!=SOCKET_ERROR)return n;
    const int error=WSAGetLastError();
    if(s.handle.load()==INVALID_SOCKET)return -kEINTR;  // closed meanwhile: the channel sees it is no longer open
    // A datagram's ICMP port unreachable is WSAECONNRESET on Windows, ECONNREFUSED on Linux.
    if(datagram && error==WSAECONNRESET)return -kECONNREFUSED;
    return -linux_errno(error);
}
const char* errno_text(int code) {
    if(code==kEAGAIN)return "Resource temporarily unavailable";if(code==kECONNREFUSED)return "Connection refused";
    if(code==kECONNRESET)return "Connection reset by peer";if(code==kETIMEDOUT)return "Connection timed out";
    if(code==kEHOSTUNREACH)return "No route to host";if(code==kENETUNREACH)return "Network is unreachable";
    if(code==kEADDRINUSE)return "Address already in use";if(code==kEADDRNOTAVAIL)return "Cannot assign requested address";
    if(code==kEACCES)return "Permission denied";if(code==kEPIPE)return "Broken pipe";if(code==kENOTCONN)return "Transport endpoint is not connected";
    if(code==kEBADF)return "Bad file descriptor";if(code==kEINVAL)return "Invalid argument";if(code==kEISCONN)return "Transport endpoint is already connected";
    if(code==kEOPNOTSUPP)return "Operation not supported";if(code==kENOPROTOOPT)return "Protocol not available";
    if(code==kEAFNOSUPPORT)return "Address family not supported by protocol";if(code==kEMSGSIZE)return "Message too long";
    return "I/O error";
}
void io_exception(JNIEnv* env,const char* type,int code) {
    auto c=env->FindClass(type);if(c){env->ThrowNew(c,errno_text(code));env->DeleteLocalRef(c);}
}
// Net.c's handleSocketError: the exception class the errno calls for.
jint socket_error(JNIEnv* env,int code) {
    const char* type="java/net/SocketException";
    if(code==kEINPROGRESS)return 0;
    if(code==kEPROTO)type="java/net/ProtocolException";
    else if(code==kECONNREFUSED || code==kETIMEDOUT || code==kENOTCONN)type="java/net/ConnectException";
    else if(code==kEHOSTUNREACH)type="java/net/NoRouteToHostException";
    else if(code==kEADDRINUSE || code==kEADDRNOTAVAIL || code==kEACCES)type="java/net/BindException";
    io_exception(env,type,code);return kIosThrown;
}
// The socket of a FileDescriptor for an NIO native: null with IOException (EBADF) thrown.
std::shared_ptr<Socket> channel_socket(JNIEnv* env,jobject fd,SOCKET& handle) {
    const jint id=descriptor_of(env,fd);if(env->ExceptionCheck())return nullptr;
    auto s=find(id);handle=s?s->handle.load():INVALID_SOCKET;
    if(!s || (handle==INVALID_SOCKET && !s->in_process())){io_exception(env,"java/io/IOException",kEBADF);return nullptr;}
    return s;
}
// IOUtil.c's convertReturnVal.
jlong io_result(JNIEnv* env,jlong n,bool reading) {
    if(n>0)return n;
    if(n==0)return reading?kIosEof:0;
    if(n==-kEAGAIN)return kIosUnavailable;
    if(n==-kEINTR)return kIosInterrupted;
    io_exception(env,"java/io/IOException",static_cast<int>(-n));return kIosThrown;
}
struct IoVecNative {void* base;size_t length;};
jlong vector_transfer(Socket& s,SOCKET handle,jlong address,jint count,bool write,bool datagram) {
    if(count<0)return -kEINVAL;
    auto* v=reinterpret_cast<IoVecNative*>(static_cast<uintptr_t>(address));jlong total=0;
    for(jint i=0;i<count;++i) {
        if(!v[i].length)continue;
        const int want=static_cast<int>(std::min<size_t>(v[i].length,0x40000000));
        const int n=transfer(s,handle,static_cast<char*>(v[i].base),want,write,datagram);
        if(n<0)return total?total:n;
        total+=n;
        if(n<want || datagram)break;
    }
    return total;
}
// IOUtil
jlong IOUtil_makePipe(JNIEnv* env,jclass,jboolean blocking) {
    auto pair=std::make_shared<Local>();std::shared_ptr<Socket> ends[2];
    for(int i=0;i<2;++i){ends[i]=std::make_shared<Socket>();ends[i]->family=AF_UNIX;ends[i]->local=pair;ends[i]->side=i;ends[i]->nonblocking=!blocking;}
    // A pipe reads at end 0 and writes at end 1: the other directions are shut, as a pipe has none.
    pair->write_shut[0]=true;pair->read_shut[1]=true;
    jint ids[2]{};
    {std::lock_guard<std::mutex> guard(table_lock);
     if(table.size()+2>kMaxSockets){io_exception(env,"java/io/IOException",kEMFILE);return 0;}
     for(int i=0;i<2;++i){ids[i]=next_id++;table.emplace(ids[i],ends[i]);}}
    return (static_cast<jlong>(ids[0])<<32)|static_cast<jlong>(static_cast<uint32_t>(ids[1]));
}
jboolean IOUtil_drain(JNIEnv* env,jclass,jint fd) {
    auto s=find(fd);if(!s || !s->in_process()){io_exception(env,"java/io/IOException",kEBADF);return JNI_FALSE;}
    char buffer[128];int total=0;
    for(;;) {
        const int n=end_read(*s,buffer,sizeof(buffer),true,false);
        if(n<0 && n!=-kEAGAIN){io_exception(env,"java/io/IOException",-n);return JNI_FALSE;}
        if(n>0)total+=n;
        if(n==static_cast<int>(sizeof(buffer)))continue;
        return total>0?JNI_TRUE:JNI_FALSE;
    }
}
void IOUtil_configureBlocking(JNIEnv* env,jclass,jobject fd,jboolean blocking) {
    const jint id=descriptor_of(env,fd);if(env->ExceptionCheck())return;
    auto s=find(id);if(!s)return;  // an owned file: regular files never block
    const SOCKET handle=s->handle.load();
    if(s->unix_end)unix_sockets()->set_nonblocking(s->unix_end,blocking?0:1);
    else if(!s->local && handle!=INVALID_SOCKET){u_long on=blocking?0:1;if(ioctlsocket(handle,FIONBIO,&on)!=0){io_exception(env,"java/io/IOException",linux_errno(WSAGetLastError()));return;}}
    s->nonblocking=!blocking;
}
// poll(2) over this table's numbers (struct pollfd: int fd; short events, revents), Linux
// event bits. In-process ends are checked between Winsock polls of at most 20 ms.
int poll_numbers(int32_t* entries,int count,jlong timeout) {
    struct Item {int index;std::shared_ptr<Socket> socket;short events;};
    std::vector<WSAPOLLFD> polled;std::vector<int> index;std::vector<Item> locals;std::vector<std::shared_ptr<Socket>> held;int invalid=0;
    auto events_of=[&](int i)->short&{return reinterpret_cast<short*>(entries+2*i+1)[0];};
    auto revents_of=[&](int i)->short&{return reinterpret_cast<short*>(entries+2*i+1)[1];};
    for(int i=0;i<count;++i) {
        revents_of(i)=0;const int32_t id=entries[2*i];if(id<0)continue;
        auto s=find(id);SOCKET handle=s?s->handle.load():INVALID_SOCKET;const short events=events_of(i);
        if(s && s->in_process())locals.push_back({i,s,events});
        else if(handle==INVALID_SOCKET){revents_of(i)=static_cast<short>(kPOLLNVAL);++invalid;}
        else {
            SHORT wanted=0;
            if(events&kPOLLIN)wanted|=POLLRDNORM;
            if(events&kPOLLPRI)wanted|=POLLRDBAND;
            if(events&kPOLLOUT)wanted|=POLLWRNORM;
            polled.push_back({handle,wanted,0});index.push_back(i);held.push_back(s);
        }
    }
    if(invalid)return invalid;
    const int limit=timeout<0?-1:static_cast<int>(std::min<jlong>(timeout,0x7fffffff));
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(limit>0?limit:0);
    int ready=0;
    for(;;) {
        int local_ready=0;
        for(auto& item:locals) {
            const jshort out=end_events(*item.socket,item.events);
            revents_of(item.index)=out;if(out)++local_ready;
        }
        int slice;
        if(local_ready)slice=0;
        else if(locals.empty())slice=limit;
        else if(limit<0)slice=20;
        else slice=static_cast<int>(std::clamp<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline-std::chrono::steady_clock::now()).count(),0,20));
        int polled_ready=0;
        if(!polled.empty()) {
            for(auto& p:polled)p.revents=0;
            polled_ready=WSAPoll(polled.data(),static_cast<ULONG>(polled.size()),slice);
            if(polled_ready==SOCKET_ERROR)return -linux_errno(WSAGetLastError());
        } else if(slice>0)Sleep(static_cast<DWORD>(slice));
        if(polled_ready || local_ready || (locals.empty() && !polled.empty()) || (limit>=0 && std::chrono::steady_clock::now()>=deadline) ||
           (locals.empty() && polled.empty() && limit>=0)) {ready=polled_ready+local_ready;break;}
        if(locals.empty() && polled.empty())Sleep(20);  // nothing to wait for and no deadline: as poll with no descriptors
    }
    for(size_t k=0;k<polled.size();++k) {
        const SHORT r=polled[k].revents;short out=0;
        if(r&(POLLRDNORM|POLLRDBAND))out|=static_cast<short>(kPOLLIN);
        if(r&POLLWRNORM)out|=static_cast<short>(kPOLLOUT);
        if(r&POLLERR)out|=static_cast<short>(kPOLLERR);
        if(r&POLLHUP)out|=static_cast<short>(kPOLLHUP);
        if(r&POLLNVAL)out|=static_cast<short>(kPOLLNVAL);
        revents_of(index[k])=out;
    }
    return ready;
}
// PollArrayWrapper (PollSelectorImpl)
jint PollArrayWrapper_poll0(JNIEnv* env,jobject,jlong address,jint count,jlong timeout) {
    const int n=poll_numbers(reinterpret_cast<int32_t*>(static_cast<uintptr_t>(address)),count,timeout);
    if(n==-kEINTR)return 0;
    if(n<0){io_exception(env,"java/io/IOException",-n);return -1;}
    return n;
}
void PollArrayWrapper_interrupt(JNIEnv* env,jclass,jint fd) {
    auto s=find(fd);char one=1;
    const int n=s && s->in_process()?end_write(*s,&one,1,true):-kEBADF;
    if(n<0 && n!=-kEAGAIN)io_exception(env,"java/io/IOException",-n);  // a full pipe already wakes the selector
}
// Net
jboolean Net_isIPv6Available0(JNIEnv*,jclass){return JNI_TRUE;}  // dual-stack Winsock sockets
jint Net_isExclusiveBindAvailable(JNIEnv*,jclass){return -1;}     // as on Linux: no exclusive bind option
jboolean Net_canIPv6SocketJoinIPv4Group0(JNIEnv*,jclass){return JNI_TRUE;}  // with IP_ADD_MEMBERSHIP, as on Linux: DatagramChannel.open() makes an IPv6 socket
jboolean Net_canJoin6WithIPv4Group0(JNIEnv*,jclass){return JNI_FALSE;}
jint Net_socket0(JNIEnv* env,jclass,jboolean prefer_ipv6,jboolean stream,jboolean,jboolean) {
    // SO_REUSEADDR (reuse) is not set: Winsock's SO_REUSEADDR would let another socket take a
    // bound port, which Linux's never does; Winsock already binds as Linux does with it.
    int family=prefer_ipv6?AF_INET6:AF_INET;
    SOCKET handle=WSASocketW(family,stream?SOCK_STREAM:SOCK_DGRAM,0,nullptr,0,WSA_FLAG_OVERLAPPED|WSA_FLAG_NO_HANDLE_INHERIT);
    if(handle==INVALID_SOCKET && family==AF_INET6 && WSAGetLastError()==WSAEAFNOSUPPORT)
        handle=WSASocketW(family=AF_INET,stream?SOCK_STREAM:SOCK_DGRAM,0,nullptr,0,WSA_FLAG_OVERLAPPED|WSA_FLAG_NO_HANDLE_INHERIT);
    if(handle==INVALID_SOCKET){io_exception(env,"java/net/SocketException",linux_errno(WSAGetLastError()));return -1;}
    if(family==AF_INET6){DWORD off=0;setsockopt(handle,IPPROTO_IPV6,IPV6_V6ONLY,reinterpret_cast<const char*>(&off),sizeof(off));}
    if(!stream)tell_unreachable(handle,false);
    auto s=std::make_shared<Socket>();s->handle=handle;s->family=family;
    std::lock_guard<std::mutex> guard(table_lock);
    if(table.size()>=kMaxSockets){closesocket(s->handle.exchange(INVALID_SOCKET));io_exception(env,"java/net/SocketException",kEMFILE);return -1;}
    const jint id=next_id++;table.emplace(id,std::move(s));return id;
}
void Net_bind0(JNIEnv* env,jclass,jobject fd,jboolean,jboolean,jobject address,jint port) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return;
    sockaddr_storage ss;int length=0;
    if(!to_sockaddr(env,address,port,s->family,ss,length)){if(!env->ExceptionCheck())socket_error(env,kEAFNOSUPPORT);return;}
    if(bind(handle,reinterpret_cast<const sockaddr*>(&ss),length)!=0)socket_error(env,linux_errno(WSAGetLastError()));
}
void Net_listen(JNIEnv* env,jclass,jobject fd,jint backlog) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return;
    if(listen(handle,backlog)!=0)socket_error(env,linux_errno(WSAGetLastError()));
}
jint Net_connect0(JNIEnv* env,jclass,jboolean,jobject fd,jobject address,jint port) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return kIosThrown;
    sockaddr_storage ss;int length=0;
    if(!to_sockaddr(env,address,port,s->family,ss,length)){if(!env->ExceptionCheck())socket_error(env,kEAFNOSUPPORT);return kIosThrown;}
    if(connect(handle,reinterpret_cast<const sockaddr*>(&ss),length)==0){if(is_datagram(handle))tell_unreachable(handle,true);return 1;}
    const int error=WSAGetLastError();
    if(error==WSAEWOULDBLOCK || error==WSAEINPROGRESS)return kIosUnavailable;
    if(error==WSAEINTR)return kIosInterrupted;
    return socket_error(env,linux_errno(error));
}
void Net_shutdown(JNIEnv* env,jclass,jobject fd,jint how) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return;
    if(s->in_process()){const int n=end_shutdown(*s,how);if(n<0 && n!=-kENOTCONN)socket_error(env,-n);return;}
    const int windows=how==0?SD_RECEIVE:how==1?SD_SEND:SD_BOTH;
    if(shutdown(handle,windows)!=0 && WSAGetLastError()!=WSAENOTCONN)socket_error(env,linux_errno(WSAGetLastError()));
}
bool local_name(JNIEnv* env,jobject fd,sockaddr_storage& ss) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return false;
    int length=sizeof(ss);std::memset(&ss,0,sizeof(ss));
    if(s->in_process() || getsockname(handle,reinterpret_cast<sockaddr*>(&ss),&length)!=0) {
        io_exception(env,"java/io/IOException",s->in_process()?kEOPNOTSUPP:linux_errno(WSAGetLastError()));return false;
    }
    return true;
}
jint Net_localPort(JNIEnv* env,jclass,jobject fd) {
    sockaddr_storage ss;if(!local_name(env,fd,ss))return -1;
    return ss.ss_family==AF_INET6?ntohs(reinterpret_cast<sockaddr_in6*>(&ss)->sin6_port):ntohs(reinterpret_cast<sockaddr_in*>(&ss)->sin_port);
}
jobject Net_localInetAddress(JNIEnv* env,jclass,jobject fd) {
    sockaddr_storage ss;if(!local_name(env,fd,ss))return nullptr;
    return to_inet_address(env,reinterpret_cast<const sockaddr*>(&ss),nullptr);
}
// Linux option levels and names (SocketOptionRegistry's values) as Winsock ones; the single-byte
// multicast options and SO_LINGER as Net.c gives them.
jint Net_getIntOption0(JNIEnv* env,jclass,jobject fd,jboolean,jint level,jint option) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return -1;
    int wl,wo;
    if(!s->in_process() && multicast_all(level,option))return 0;
    if(s->in_process() || !windows_option(level,option,wl,wo)){io_exception(env,"java/net/SocketException",kENOPROTOOPT);return -1;}
    if(wl==SOL_SOCKET && wo==SO_LINGER) {
        linger l{};int length=sizeof(l);
        if(getsockopt(handle,SOL_SOCKET,SO_LINGER,reinterpret_cast<char*>(&l),&length)!=0){io_exception(env,"java/net/SocketException",linux_errno(WSAGetLastError()));return -1;}
        return l.l_onoff?static_cast<jint>(l.l_linger):-1;
    }
    int value=0;int length=sizeof(value);
    if(getsockopt(handle,wl,wo,reinterpret_cast<char*>(&value),&length)!=0){io_exception(env,"java/net/SocketException",linux_errno(WSAGetLastError()));return -1;}
    if(wl==SOL_SOCKET && wo==SO_ERROR)return value?linux_errno(value):0;
    if(wl==SOL_SOCKET && wo==SO_TYPE)return value==SOCK_STREAM?kSOCK_STREAM:value==SOCK_DGRAM?kSOCK_DGRAM:value;
    return value;
}
void Net_setIntOption0(JNIEnv* env,jclass,jobject fd,jboolean,jint level,jint option,jint argument,jboolean) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return;
    int wl,wo;
    if(!s->in_process() && multicast_all(level,option) && argument==0)return;
    if(s->in_process() || !windows_option(level,option,wl,wo)){io_exception(env,"java/net/SocketException",kENOPROTOOPT);return;}
    int result;
    if(wl==SOL_SOCKET && wo==SO_LINGER) {
        linger l{static_cast<u_short>(argument>=0),static_cast<u_short>(argument>=0?argument:0)};
        result=setsockopt(handle,SOL_SOCKET,SO_LINGER,reinterpret_cast<const char*>(&l),sizeof(l));
    } else if(wl==SOL_SOCKET && wo==SO_REUSEADDR && !is_datagram(handle))result=0;  // as Net_socket0: Linux's meaning is Winsock's default; datagram sockets share a port with it on both
    else result=setsockopt(handle,wl,wo,reinterpret_cast<const char*>(&argument),sizeof(argument));
    if(result!=0)io_exception(env,"java/net/SocketException",linux_errno(WSAGetLastError()));
}
// Multicast membership and interfaces, as libnio's Net.c. Sources that are blocked or let in one by one are not offered (IOS_UNAVAILABLE, as Net.c answers).
jint Net_joinOrDrop4(JNIEnv* env,jclass,jboolean join,jobject fd,jint group,jint from,jint source) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return kIosThrown;
    if(s->in_process() || source)return socket_error(env,kENOPROTOOPT);
    ip_mreq request{};request.imr_multiaddr.s_addr=htonl(static_cast<u_long>(group));request.imr_interface.s_addr=htonl(static_cast<u_long>(from));
    if(setsockopt(handle,IPPROTO_IP,join?IP_ADD_MEMBERSHIP:IP_DROP_MEMBERSHIP,reinterpret_cast<const char*>(&request),sizeof request)==0)return 0;
    return socket_error(env,linux_errno(WSAGetLastError()));
}
jint Net_blockOrUnblock4(JNIEnv*,jclass,jboolean,jobject,jint,jint,jint){return kIosUnavailable;}
jint Net_joinOrDrop6(JNIEnv* env,jclass,jboolean join,jobject fd,jbyteArray group,jint index,jbyteArray source) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return kIosThrown;
    if(s->in_process() || source || !group || env->GetArrayLength(group)!=16)return socket_error(env,kENOPROTOOPT);
    sockaddr_storage where{};auto& v6=reinterpret_cast<sockaddr_in6&>(where);v6.sin6_family=AF_INET6;
    env->GetByteArrayRegion(group,0,16,reinterpret_cast<jbyte*>(&v6.sin6_addr));
    return change_group(handle,join,where,index)==0?0:socket_error(env,linux_errno(WSAGetLastError()));
}
jint Net_blockOrUnblock6(JNIEnv*,jclass,jboolean,jobject,jbyteArray,jint,jbyteArray){return kIosUnavailable;}
void Net_setInterface4(JNIEnv* env,jclass,jobject fd,jint from) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return;
    const DWORD value=htonl(static_cast<u_long>(from));
    if(s->in_process())io_exception(env,"java/net/SocketException",kENOPROTOOPT);
    else if(setsockopt(handle,IPPROTO_IP,IP_MULTICAST_IF,reinterpret_cast<const char*>(&value),sizeof value)!=0)io_exception(env,"java/net/SocketException",linux_errno(WSAGetLastError()));
}
jint Net_getInterface4(JNIEnv* env,jclass,jobject fd) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return -1;
    DWORD value=0;int size=sizeof value;
    if(s->in_process() || getsockopt(handle,IPPROTO_IP,IP_MULTICAST_IF,reinterpret_cast<char*>(&value),&size)!=0)return 0;  // INADDR_ANY: the default interface
    return static_cast<jint>(ntohl(value));
}
void Net_setInterface6(JNIEnv* env,jclass,jobject fd,jint index) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return;
    if(s->in_process())io_exception(env,"java/net/SocketException",kENOPROTOOPT);
    else if(set_multicast_interface(handle,true,index)!=0)io_exception(env,"java/net/SocketException",linux_errno(WSAGetLastError()));
}
jint Net_getInterface6(JNIEnv* env,jclass,jobject fd) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return -1;
    return s->in_process()?0:std::max<jint>(multicast_interface6(handle),0);
}
jint Net_poll(JNIEnv* env,jclass,jobject fd,jint events,jlong timeout) {
    const jint id=descriptor_of(env,fd);if(env->ExceptionCheck())return kIosThrown;
    int32_t entry[2]{id,0};reinterpret_cast<short*>(entry+1)[0]=static_cast<short>(events);
    const int n=poll_numbers(entry,1,timeout<-1?-1:timeout);
    if(n>=0)return reinterpret_cast<short*>(entry+1)[1];
    if(n==-kEINTR)return kIosInterrupted;
    return socket_error(env,-n);
}
jshort Net_pollinValue(JNIEnv*,jclass){return static_cast<jshort>(kPOLLIN);}
jshort Net_polloutValue(JNIEnv*,jclass){return static_cast<jshort>(kPOLLOUT);}
jshort Net_pollerrValue(JNIEnv*,jclass){return static_cast<jshort>(kPOLLERR);}
jshort Net_pollhupValue(JNIEnv*,jclass){return static_cast<jshort>(kPOLLHUP);}
jshort Net_pollnvalValue(JNIEnv*,jclass){return static_cast<jshort>(kPOLLNVAL);}
jshort Net_pollconnValue(JNIEnv*,jclass){return static_cast<jshort>(kPOLLOUT);}
// SocketChannelImpl
jint SocketChannelImpl_checkConnect(JNIEnv* env,jclass,jobject fd,jboolean block,jboolean ready) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return kIosThrown;
    if(s->in_process())return 1;
    bool happened=true;
    if(!ready) {
        // A failed connect is POLLERR/POLLHUP to WSAPoll (Linux reports POLLOUT); either ends the wait.
        WSAPOLLFD p{handle,POLLWRNORM,0};const int result=WSAPoll(&p,1,block?-1:0);
        if(result==SOCKET_ERROR){io_exception(env,"java/io/IOException",linux_errno(WSAGetLastError()));return kIosThrown;}
        if(!block && result==0)return kIosUnavailable;
        happened=p.revents!=0;
    }
    if(!happened)return 0;
    int error=0;int length=sizeof(error);
    if(getsockopt(handle,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&error),&length)!=0){socket_error(env,linux_errno(WSAGetLastError()));return JNI_FALSE;}
    if(error){socket_error(env,linux_errno(error));return JNI_FALSE;}
    return 1;
}
jint SocketChannelImpl_sendOutOfBandData(JNIEnv* env,jclass,jobject fd,jbyte data) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return kIosThrown;
    if(s->in_process()){io_exception(env,"java/io/IOException",kEOPNOTSUPP);return kIosThrown;}
    const char byte=static_cast<char>(data);
    if(send(handle,&byte,1,MSG_OOB)==1)return 1;
    return static_cast<jint>(io_result(env,-linux_errno(WSAGetLastError()),false));
}
// ServerSocketChannelImpl
void ServerSocketChannelImpl_initIDs(JNIEnv*,jclass){}
jint ServerSocketChannelImpl_accept0(JNIEnv* env,jobject,jobject server,jobject accepted_fd,jobjectArray address_out) {
    SOCKET handle;auto s=channel_socket(env,server,handle);if(!s)return kIosThrown;
    sockaddr_storage ss{};int length=sizeof(ss);
    SOCKET accepted=accept(handle,reinterpret_cast<sockaddr*>(&ss),&length);
    if(accepted==INVALID_SOCKET) {
        const int error=WSAGetLastError();
        if(error==WSAEWOULDBLOCK)return kIosUnavailable;
        if(error==WSAEINTR)return kIosInterrupted;
        io_exception(env,"java/io/IOException",linux_errno(error));return kIosThrown;
    }
    // A new connection blocks, as Linux's accept gives it (Winsock would inherit FIONBIO).
    u_long off=0;ioctlsocket(accepted,FIONBIO,&off);
    auto child=std::make_shared<Socket>();child->handle=accepted;child->family=s->family;
    jint id=0;
    {std::lock_guard<std::mutex> guard(table_lock);if(table.size()<kMaxSockets){id=next_id++;table.emplace(id,child);}}
    if(!id){io_exception(env,"java/io/IOException",kEMFILE);return kIosThrown;}  // child's destructor closes the connection
    auto type=env->GetObjectClass(accepted_fd);auto field=env->GetFieldID(type,"descriptor","I");env->DeleteLocalRef(type);
    if(!field)return kIosThrown;
    env->SetIntField(accepted_fd,field,id);
    auto address=to_socket_address(env,reinterpret_cast<const sockaddr*>(&ss));if(!address)return kIosThrown;
    env->SetObjectArrayElement(address_out,0,address);env->DeleteLocalRef(address);
    return 1;
}
// DatagramChannelImpl and DatagramDispatcher
void DatagramChannelImpl_initIDs(JNIEnv*,jclass){}
void DatagramChannelImpl_disconnect0(JNIEnv* env,jclass,jobject fd,jboolean) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return;
    if(s->in_process()){io_exception(env,"java/io/IOException",kEOPNOTSUPP);return;}
    if(!forget_peer(handle,s->family))socket_error(env,linux_errno(WSAGetLastError()));
}
jint DatagramChannelImpl_receive0(JNIEnv* env,jobject channel,jobject fd,jlong address,jint length,jboolean connected) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return kIosThrown;
    if(s->in_process()){io_exception(env,"java/io/IOException",kEOPNOTSUPP);return kIosThrown;}
    sockaddr_storage ss{};int n;
    for(;;) {
        int ss_length=sizeof(ss);
        n=recvfrom(handle,reinterpret_cast<char*>(static_cast<uintptr_t>(address)),length,0,reinterpret_cast<sockaddr*>(&ss),&ss_length);
        if(n!=SOCKET_ERROR)break;
        const int error=WSAGetLastError();
        if(error==WSAEWOULDBLOCK)return kIosUnavailable;
        if(error==WSAEINTR)return kIosInterrupted;
        if(error==WSAEMSGSIZE){n=length;break;}  // truncated, as Linux's recvfrom returns the part that fits
        if(error==WSAECONNRESET) {
            if(!connected)continue;  // an earlier send's ICMP port unreachable: retried, as Net.c does
            io_exception(env,"java/net/PortUnreachableException",kECONNREFUSED);return kIosThrown;
        }
        return socket_error(env,linux_errno(error));
    }
    jint port=0;auto sender=to_inet_address(env,reinterpret_cast<const sockaddr*>(&ss),&port);if(!sender)return kIosThrown;
    auto type=env->GetObjectClass(channel);
    auto sender_field=env->GetFieldID(type,"sender","Ljava/net/SocketAddress;");
    auto address_field=env->GetFieldID(type,"cachedSenderInetAddress","Ljava/net/InetAddress;");
    auto port_field=env->GetFieldID(type,"cachedSenderPort","I");env->DeleteLocalRef(type);
    if(!sender_field || !address_field || !port_field)return kIosThrown;
    auto isa=env->FindClass("java/net/InetSocketAddress");auto constructor=env->GetMethodID(isa,"<init>","(Ljava/net/InetAddress;I)V");
    jobject socket_address=constructor?env->NewObject(isa,constructor,sender,port):nullptr;env->DeleteLocalRef(isa);
    if(!socket_address)return kIosThrown;
    env->SetObjectField(channel,address_field,sender);env->SetIntField(channel,port_field,port);env->SetObjectField(channel,sender_field,socket_address);
    env->DeleteLocalRef(socket_address);env->DeleteLocalRef(sender);
    return n;
}
jint DatagramChannelImpl_send0(JNIEnv* env,jobject,jboolean,jobject fd,jlong address,jint length,jobject target,jint port) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return kIosThrown;
    if(s->in_process()){io_exception(env,"java/io/IOException",kEOPNOTSUPP);return kIosThrown;}
    sockaddr_storage ss;int ss_length=0;
    if(!to_sockaddr(env,target,port,s->family,ss,ss_length)){if(!env->ExceptionCheck())socket_error(env,kEAFNOSUPPORT);return kIosThrown;}
    const int n=sendto(handle,reinterpret_cast<const char*>(static_cast<uintptr_t>(address)),length,0,reinterpret_cast<const sockaddr*>(&ss),ss_length);
    if(n!=SOCKET_ERROR)return n;
    const int error=WSAGetLastError();
    if(error==WSAEWOULDBLOCK)return kIosUnavailable;
    if(error==WSAEINTR)return kIosInterrupted;
    if(error==WSAECONNRESET){io_exception(env,"java/net/PortUnreachableException",kECONNREFUSED);return kIosThrown;}
    return socket_error(env,linux_errno(error));
}
jlong datagram_io(JNIEnv* env,jobject fd,jlong address,jint length,bool write,bool vector) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return kIosThrown;
    const jlong n=vector?vector_transfer(*s,handle,address,length,write,true)
                        :transfer(*s,handle,reinterpret_cast<char*>(static_cast<uintptr_t>(address)),length,write,true);
    if(n==-kECONNREFUSED){io_exception(env,"java/net/PortUnreachableException",kECONNREFUSED);return kIosThrown;}
    if(n==0 && !write)return 0;  // a datagram of no bytes, not end of stream
    return io_result(env,n,!write);
}
jint DatagramDispatcher_read0(JNIEnv* env,jclass,jobject fd,jlong address,jint length){return static_cast<jint>(datagram_io(env,fd,address,length,false,false));}
jlong DatagramDispatcher_readv0(JNIEnv* env,jclass,jobject fd,jlong address,jint length){return datagram_io(env,fd,address,length,false,true);}
jint DatagramDispatcher_write0(JNIEnv* env,jclass,jobject fd,jlong address,jint length){return static_cast<jint>(datagram_io(env,fd,address,length,true,false));}
jlong DatagramDispatcher_writev0(JNIEnv* env,jclass,jobject fd,jlong address,jint length){return datagram_io(env,fd,address,length,true,true);}

// ------------------------------------------------------------------ android.net.LocalSocketImpl
// The framework's natives (android_net_LocalSocketImpl.cpp) over the same AF_UNIX sockets. A name
// reaches only this process: another app, or Android's own daemons in /dev/socket, are not there.
std::shared_ptr<Socket> local_socket(JNIEnv* env,jobject fd) {
    const jint id=descriptor_of(env,fd);if(env->ExceptionCheck())return nullptr;
    auto s=find(id);
    if(!s || !s->unix_end){jniThrowIOException(env,s?kENOTSOCK:kEBADF);return nullptr;}
    return s;
}
// socket_make_sockaddr_un: the address of a name in a LocalSocketAddress.Namespace.
bool local_address(JNIEnv* env,jstring name,jint space,char (&out)[2+kUnixPathMax],uint32_t& length,std::string& path) {
    if(!name){jniThrowNullPointerException(env,nullptr);return false;}
    const char* chars=env->GetStringUTFChars(name,nullptr);if(!chars)return false;
    path=chars;env->ReleaseStringUTFChars(name,chars);
    if(space==1)path="/dev/socket/"+path;  // RESERVED
    else if(space!=0 && space!=2){jniThrowIOException(env,kEINVAL);return false;}
    if(path.size()+1>static_cast<size_t>(kUnixPathMax)){jniThrowIOException(env,kENAMETOOLONG);return false;}
    std::memset(out,0,sizeof out);std::memcpy(out,&kLinuxAfUnix,2);
    std::memcpy(out+2+(space==0?1:0),path.data(),path.size());length=static_cast<uint32_t>(2+path.size()+1);
    if(space==0)path.clear();
    return true;
}
void LocalSocketImpl_connectLocal(JNIEnv* env,jobject,jobject fd,jstring name,jint space) {
    char where[2+kUnixPathMax];uint32_t length=0;std::string path;
    if(!local_address(env,name,space,where,length,path))return;
    auto s=local_socket(env,fd);if(!s)return;
    const int n=unix_result(*s,unix_sockets()->connect(s->unix_end,where,length));if(n<0)jniThrowIOException(env,-n);
}
void LocalSocketImpl_bindLocal(JNIEnv* env,jobject,jobject fd,jstring name,jint space) {
    char where[2+kUnixPathMax];uint32_t length=0;std::string path;
    if(!local_address(env,name,space,where,length,path))return;
    auto s=local_socket(env,fd);if(!s)return;
    if(!path.empty()) {  // as socket_local_server_bind: a name left from before goes first
        auto os=env->FindClass("android/system/Os");auto unlink=os?env->GetStaticMethodID(os,"unlink","(Ljava/lang/String;)V"):nullptr;
        auto text=unlink?env->NewStringUTF(path.c_str()):nullptr;
        if(text)env->CallStaticVoidMethod(os,unlink,text);
        if(env->ExceptionCheck())env->ExceptionClear();  // (not there)
        if(text)env->DeleteLocalRef(text);
        if(os)env->DeleteLocalRef(os);
    }
    const int n=unix_result(*s,unix_sockets()->bind(s->unix_end,where,length));if(n<0)jniThrowIOException(env,-n);
}
// Another number for a descriptor that travels with data: the sender may close its own at once.
jint duplicate_number(jint id,int& error) {
    jint copy=-1;error=0;if(AndroDosFileFcntl(id,kF_DUPFD_CLOEXEC,&copy,&error))return copy;
    std::lock_guard<std::mutex> guard(table_lock);const auto it=table.find(id);
    if(it==table.end()){error=kEBADF;return -1;}
    if(table.size()>=kMaxSockets){error=kEMFILE;return -1;}
    auto s=it->second;copy=next_id++;table.emplace(copy,std::move(s));return copy;
}
constexpr int kMaxLocalDescriptors=64;
// Bytes read (0: end of stream), or -1 with an exception; received descriptors go to
// inboundFileDescriptors.
int local_receive(JNIEnv* env,jobject impl,Socket& s,char* data,int count) {
    int fds[kMaxLocalDescriptors],got=0,flags=0;
    int n=read_result(s,unix_sockets()->receive(s.unix_end,data,static_cast<size_t>(count),0,fds,kMaxLocalDescriptors,&got,&flags));
    if(n==-kEPIPE)n=0;
    if(got>0) {
        int made=0;auto type=env->FindClass("java/io/FileDescriptor");auto constructor=type?env->GetMethodID(type,"<init>","()V"):nullptr;
        auto field=constructor?env->GetFieldID(type,"descriptor","I"):nullptr;auto array=field?env->NewObjectArray(got,type,nullptr):nullptr;
        for(;array && made<got;++made) {
            auto item=env->NewObject(type,constructor);if(!item)break;
            env->SetIntField(item,field,fds[made]);env->SetObjectArrayElement(array,made,item);env->DeleteLocalRef(item);
        }
        if(type)env->DeleteLocalRef(type);
        if(made<got){for(int i=made;i<got;++i)AndroDosCloseDescriptor(fds[i]);return -1;}
        auto impl_type=env->GetObjectClass(impl);auto inbound=env->GetFieldID(impl_type,"inboundFileDescriptors","[Ljava/io/FileDescriptor;");env->DeleteLocalRef(impl_type);
        if(!inbound)return -1;
        env->SetObjectField(impl,inbound,array);env->DeleteLocalRef(array);
    }
    if(n<0){jniThrowIOException(env,-n);return -1;}
    return n;
}
jint LocalSocketImpl_read(JNIEnv* env,jobject impl,jobject fd) {
    auto s=local_socket(env,fd);if(!s)return 0;
    char byte=0;const int n=local_receive(env,impl,*s,&byte,1);
    return n<0?0:n==0?-1:static_cast<jint>(static_cast<unsigned char>(byte));
}
bool local_range(JNIEnv* env,jbyteArray buffer,jint offset,jint count) {
    if(!buffer){jniThrowNullPointerException(env,nullptr);return false;}
    if(offset<0 || count<0 || count>env->GetArrayLength(buffer)-offset){jniThrowException(env,"java/lang/ArrayIndexOutOfBoundsException",nullptr);return false;}
    return true;
}
jint LocalSocketImpl_readba(JNIEnv* env,jobject impl,jbyteArray buffer,jint offset,jint count,jobject fd) {
    if(!local_range(env,buffer,offset,count))return -1;
    if(count==0)return 0;
    auto s=local_socket(env,fd);if(!s)return -1;
    std::vector<char> data(static_cast<size_t>(std::min<jint>(count,262144)));
    const int n=local_receive(env,impl,*s,data.data(),static_cast<int>(data.size()));if(n<=0)return -1;
    env->SetByteArrayRegion(buffer,offset,n,reinterpret_cast<const jbyte*>(data.data()));return n;
}
// All of the data; outboundFileDescriptors travel with its first piece.
void local_send(JNIEnv* env,jobject impl,Socket& s,const char* data,size_t count) {
    auto type=env->GetObjectClass(impl);auto field=env->GetFieldID(type,"outboundFileDescriptors","[Ljava/io/FileDescriptor;");env->DeleteLocalRef(type);if(!field)return;
    auto array=static_cast<jobjectArray>(env->GetObjectField(impl,field));const jsize wanted=array?env->GetArrayLength(array):0;
    std::vector<int> fds;int error=0;
    for(jsize i=0;i<wanted && !error && !env->ExceptionCheck();++i) {
        auto item=env->GetObjectArrayElement(array,i);const jint id=descriptor_of(env,item);if(env->ExceptionCheck())break;
        const jint copy=duplicate_number(id,error);if(!error)fds.push_back(copy);
        env->DeleteLocalRef(item);
    }
    if(array)env->DeleteLocalRef(array);
    if(error || env->ExceptionCheck()){for(const int fd:fds)AndroDosCloseDescriptor(fd);if(error)jniThrowIOException(env,error);return;}
    const auto close_number=[](int fd){AndroDosCloseDescriptor(fd);};
    for(size_t done=0;;) {
        const int n=unix_result(s,unix_sockets()->send(s.unix_end,data+done,count-done,kLinuxMsgNoSignal,fds.data(),static_cast<int>(fds.size()),close_number));
        fds.clear();if(n<0){jniThrowIOException(env,-n);return;}
        done+=static_cast<size_t>(n);if(done>=count)return;
    }
}
void LocalSocketImpl_write(JNIEnv* env,jobject impl,jint value,jobject fd) {
    auto s=local_socket(env,fd);if(!s)return;
    const char byte=static_cast<char>(value);local_send(env,impl,*s,&byte,1);
}
void LocalSocketImpl_writeba(JNIEnv* env,jobject impl,jbyteArray buffer,jint offset,jint count,jobject fd) {
    if(!local_range(env,buffer,offset,count))return;
    auto s=local_socket(env,fd);if(!s)return;
    std::vector<char> data(static_cast<size_t>(count));env->GetByteArrayRegion(buffer,offset,count,reinterpret_cast<jbyte*>(data.data()));
    local_send(env,impl,*s,data.data(),data.size());
}
jobject LocalSocketImpl_getPeerCredentials(JNIEnv* env,jobject,jobject fd) {
    auto s=local_socket(env,fd);if(!s)return nullptr;
    int32_t cred[3]{};uint32_t size=sizeof cred;constexpr int kSoPeerCred=17;
    const int n=unix_result(*s,unix_sockets()->get_option(s->unix_end,kSOL_SOCKET,kSoPeerCred,cred,&size));
    if(n<0){jniThrowIOException(env,-n);return nullptr;}
    auto type=env->FindClass("android/net/Credentials");auto constructor=type?env->GetMethodID(type,"<init>","(III)V"):nullptr;
    jobject result=constructor?env->NewObject(type,constructor,cred[0],cred[1],cred[2]):nullptr;
    if(type)env->DeleteLocalRef(type);
    return result;
}
JNINativeMethod local_socket_methods[]={
    MAKE_JNI_NATIVE_METHOD("connectLocal","(Ljava/io/FileDescriptor;Ljava/lang/String;I)V",LocalSocketImpl_connectLocal),
    MAKE_JNI_NATIVE_METHOD("bindLocal","(Ljava/io/FileDescriptor;Ljava/lang/String;I)V",LocalSocketImpl_bindLocal),
    MAKE_JNI_NATIVE_METHOD("read_native","(Ljava/io/FileDescriptor;)I",LocalSocketImpl_read),
    MAKE_JNI_NATIVE_METHOD("readba_native","([BIILjava/io/FileDescriptor;)I",LocalSocketImpl_readba),
    MAKE_JNI_NATIVE_METHOD("writeba_native","([BIILjava/io/FileDescriptor;)V",LocalSocketImpl_writeba),
    MAKE_JNI_NATIVE_METHOD("write_native","(ILjava/io/FileDescriptor;)V",LocalSocketImpl_write),
    MAKE_JNI_NATIVE_METHOD("getPeerCredentials_native","(Ljava/io/FileDescriptor;)Landroid/net/Credentials;",LocalSocketImpl_getPeerCredentials)
};

JNINativeMethod linux_methods[]={
    MAKE_JNI_NATIVE_METHOD("socket","(III)Ljava/io/FileDescriptor;",Linux_socket),
    MAKE_JNI_NATIVE_METHOD("connect","(Ljava/io/FileDescriptor;Ljava/net/InetAddress;I)V",Linux_connect),
    MAKE_JNI_NATIVE_METHOD("connect","(Ljava/io/FileDescriptor;Ljava/net/SocketAddress;)V",Linux_connectSocketAddress),
    MAKE_JNI_NATIVE_METHOD("bind","(Ljava/io/FileDescriptor;Ljava/net/InetAddress;I)V",Linux_bind),
    MAKE_JNI_NATIVE_METHOD("bind","(Ljava/io/FileDescriptor;Ljava/net/SocketAddress;)V",Linux_bindSocketAddress),
    MAKE_JNI_NATIVE_METHOD("listen","(Ljava/io/FileDescriptor;I)V",Linux_listen),
    MAKE_JNI_NATIVE_METHOD("accept","(Ljava/io/FileDescriptor;Ljava/net/SocketAddress;)Ljava/io/FileDescriptor;",Linux_accept),
    MAKE_JNI_NATIVE_METHOD("sendtoBytes","(Ljava/io/FileDescriptor;Ljava/lang/Object;IIILjava/net/InetAddress;I)I",Linux_sendtoBytes),
    MAKE_JNI_NATIVE_METHOD("sendtoBytes","(Ljava/io/FileDescriptor;Ljava/lang/Object;IIILjava/net/SocketAddress;)I",Linux_sendtoBytesSocketAddress),
    MAKE_JNI_NATIVE_METHOD("setsockoptByte","(Ljava/io/FileDescriptor;III)V",Linux_setsockoptByte),
    MAKE_JNI_NATIVE_METHOD("setsockoptIpMreqn","(Ljava/io/FileDescriptor;III)V",Linux_setsockoptIpMreqn),
    MAKE_JNI_NATIVE_METHOD("setsockoptGroupReq","(Ljava/io/FileDescriptor;IILandroid/system/StructGroupReq;)V",Linux_setsockoptGroupReq),
    MAKE_JNI_NATIVE_METHOD("recvfromBytes","(Ljava/io/FileDescriptor;Ljava/lang/Object;IIILjava/net/InetSocketAddress;)I",Linux_recvfromBytes),
    MAKE_JNI_NATIVE_METHOD("shutdown","(Ljava/io/FileDescriptor;I)V",Linux_shutdown),
    MAKE_JNI_NATIVE_METHOD("getsockname","(Ljava/io/FileDescriptor;)Ljava/net/SocketAddress;",Linux_getsockname),
    MAKE_JNI_NATIVE_METHOD("getpeername","(Ljava/io/FileDescriptor;)Ljava/net/SocketAddress;",Linux_getpeername),
    MAKE_JNI_NATIVE_METHOD("getsockoptInt","(Ljava/io/FileDescriptor;II)I",Linux_getsockoptInt),
    MAKE_JNI_NATIVE_METHOD("setsockoptInt","(Ljava/io/FileDescriptor;III)V",Linux_setsockoptInt),
    MAKE_JNI_NATIVE_METHOD("getsockoptLinger","(Ljava/io/FileDescriptor;II)Landroid/system/StructLinger;",Linux_getsockoptLinger),
    MAKE_JNI_NATIVE_METHOD("setsockoptLinger","(Ljava/io/FileDescriptor;IILandroid/system/StructLinger;)V",Linux_setsockoptLinger),
    MAKE_JNI_NATIVE_METHOD("getsockoptTimeval","(Ljava/io/FileDescriptor;II)Landroid/system/StructTimeval;",Linux_getsockoptTimeval),
    MAKE_JNI_NATIVE_METHOD("setsockoptTimeval","(Ljava/io/FileDescriptor;IILandroid/system/StructTimeval;)V",Linux_setsockoptTimeval),
    MAKE_JNI_NATIVE_METHOD("fcntlVoid","(Ljava/io/FileDescriptor;I)I",Linux_fcntlVoid),
    MAKE_JNI_NATIVE_METHOD("fcntlInt","(Ljava/io/FileDescriptor;II)I",Linux_fcntlInt),
    MAKE_JNI_NATIVE_METHOD("ioctlInt","(Ljava/io/FileDescriptor;I)I",Linux_ioctlInt),
    MAKE_JNI_NATIVE_METHOD("poll","([Landroid/system/StructPollfd;I)I",Linux_poll),
    MAKE_JNI_NATIVE_METHOD("android_getaddrinfo","(Ljava/lang/String;Landroid/system/StructAddrinfo;I)[Ljava/net/InetAddress;",Linux_android_getaddrinfo),
    MAKE_JNI_NATIVE_METHOD("gai_strerror","(I)Ljava/lang/String;",Linux_gai_strerror),
    MAKE_JNI_NATIVE_METHOD("getnameinfo","(Ljava/net/InetAddress;I)Ljava/lang/String;",Linux_getnameinfo),
    MAKE_JNI_NATIVE_METHOD("inet_pton","(ILjava/lang/String;)Ljava/net/InetAddress;",Linux_inet_pton),
    MAKE_JNI_NATIVE_METHOD("socketpair","(IIILjava/io/FileDescriptor;Ljava/io/FileDescriptor;)V",Linux_socketpair),
    MAKE_JNI_NATIVE_METHOD("dup2","(Ljava/io/FileDescriptor;I)Ljava/io/FileDescriptor;",Linux_dup2)
};
}

// LocalSocket and LocalServerSocket: framework_services.cpp, in the VM's module, calls this
// through GetProcAddress once framework.jar is there.
extern "C" bool AndroDosGuestRegisterLocalSocket(JNIEnv* env) {
    auto type=env->FindClass("android/net/LocalSocketImpl");if(!type)return false;
    const bool bound=env->RegisterNatives(type,local_socket_methods,NELEM(local_socket_methods))==JNI_OK;env->DeleteLocalRef(type);
    return bound && !env->ExceptionCheck();
}

// Owned files' close, for a descriptor that is not a file: closes the socket
// (threads blocked on it return), true if it was one.
bool AndroDosCloseSocket(jint id) {
    std::shared_ptr<Socket> s;
    {std::lock_guard<std::mutex> guard(table_lock);auto it=table.find(id);if(it==table.end())return false;s=it->second;table.erase(it);owners.erase(id);}
    release_unreferenced(std::move(s));
    return true;
}

// Another number of the same socket or pipe end; -1 for a number that is not one of this table's.
jint AndroDosDupSocket(jint id) {
    std::lock_guard<std::mutex> guard(table_lock);
    const auto it=table.find(id);if(it==table.end() || table.size()>=kMaxSockets)return -1;
    auto s=it->second;const jint copy=next_id++;table.emplace(copy,std::move(s));return copy;
}
// An in-process end that goes to another process (a descriptor in a Binder
// transaction, owned_files.cpp): its bytes go through two Windows pipes. Here
// a number of its own keeps the end open; there the app gets one end of a new
// pair, and the pipes are joined to the other. Each message is a u32 length and
// its bytes, so that datagrams stay whole. The end of one direction is the end
// of its pipe; a peer that is gone is seen when the next message meets it.
namespace {
constexpr uint32_t kMostAtOnce=262144;
bool pipe_all(HANDLE pipe,char* data,DWORD count,bool write) {
    for(DWORD done=0;done<count;) {
        DWORD n=0;
        if(!(write?WriteFile(pipe,data+done,count-done,&n,nullptr):ReadFile(pipe,data+done,count-done,&n,nullptr)) || !n)return false;
        done+=n;
    }
    return true;
}
// The app may have made its end non-blocking: then this waits for it here.
int end_transfer(Socket& s,char* data,int count,bool write) {
    for(DWORD wait=1;;wait=std::min<DWORD>(wait*2,20)) {
        const int n=write?end_write(s,data,count,false):end_read(s,data,count,false,false);
        if(n!=-kEAGAIN && n!=-kEINTR)return n;
        Sleep(wait);
    }
}
void leave_by_pipe(const std::shared_ptr<Socket>& s,HANDLE pipe) {
    std::vector<char> data(sizeof(uint32_t)+kMostAtOnce);
    for(;;) {
        const int n=end_transfer(*s,data.data()+sizeof(uint32_t),static_cast<int>(kMostAtOnce),false);if(n<=0)break;
        const auto length=static_cast<uint32_t>(n);std::memcpy(data.data(),&length,sizeof(length));
        if(!pipe_all(pipe,data.data(),static_cast<DWORD>(sizeof(length)+length),true)){end_shutdown(*s,kSHUT_RD);break;}
    }
    CloseHandle(pipe);
}
void arrive_by_pipe(const std::shared_ptr<Socket>& s,HANDLE pipe) {
    std::vector<char> data(kMostAtOnce);
    for(uint32_t length=0;pipe_all(pipe,reinterpret_cast<char*>(&length),sizeof(length),false) && length<=kMostAtOnce && pipe_all(pipe,data.data(),length,false);) {
        uint32_t done=0;
        while(done<length){const int n=end_transfer(*s,data.data()+done,static_cast<int>(length-done),true);if(n<=0)break;done+=static_cast<uint32_t>(n);}
        if(done<length)break;
    }
    CloseHandle(pipe);end_shutdown(*s,kSHUT_WR);
}
// Joins an end to the two pipes until both directions ended; then number `id`, which keeps it open, closes.
void join_pipes(std::shared_ptr<Socket> s,HANDLE from,HANDLE to,jint id) {
    std::thread([s=std::move(s),from,to,id]() mutable {
        std::thread leaving([&s,to]{leave_by_pipe(s,to);});
        arrive_by_pipe(s,from);leaving.join();
        s.reset();if(id>=0)AndroDosCloseSocket(id);
    }).detach();
}
}
// `out`: the handles for the other process (its reading end, then its writing
// one), to be sent to it or closed. *type is the socket's (SOCK_STREAM, ...).
// False for a number that is not a connected in-process end: a socket of the
// network stays in the process that opened it.
bool AndroDosSendSocket(jint id,HANDLE out[2],jint* type) {
    auto s=find(id);if(!s || !s->in_process())return false;
    *type=kSOCK_STREAM;
    if(s->unix_end) {
        char where[2+kUnixPathMax];uint32_t length=sizeof(where);
        if(unix_sockets()->name(s->unix_end,1,where,&length)<0)return false;  // not connected
        int32_t kind=0;length=sizeof(kind);
        if(unix_sockets()->get_option(s->unix_end,kSOL_SOCKET,kSO_TYPE,&kind,&length)<0)return false;
        *type=kind;
    }
    HANDLE there_reads=nullptr,here_writes=nullptr,here_reads=nullptr,there_writes=nullptr;
    if(!CreatePipe(&there_reads,&here_writes,nullptr,65536))return false;
    const jint keeps=CreatePipe(&here_reads,&there_writes,nullptr,65536)?AndroDosDupSocket(id):-1;
    if(keeps<0){for(HANDLE h:{there_reads,here_writes,here_reads,there_writes})if(h)CloseHandle(h);return false;}
    join_pipes(std::move(s),here_reads,here_writes,keeps);
    out[0]=there_reads;out[1]=there_writes;return true;
}
// The other side: a number for the end those handles lead to; they are this function's in every case. -1: none.
jint AndroDosReceiveSocket(HANDLE from,HANDLE to,jint type) {
    void* raw[2]{};
    if(!unix_sockets() || (type!=kSOCK_STREAM && type!=kSOCK_DGRAM && type!=kSOCK_SEQPACKET) || unix_sockets()->pair(type,raw)<0) {
        CloseHandle(from);CloseHandle(to);return -1;
    }
    auto mine=new_unix_socket(raw[0],false),theirs=new_unix_socket(raw[1],false);jint id=-1;
    {std::lock_guard<std::mutex> guard(table_lock);if(table.size()<kMaxSockets){id=next_id++;table.emplace(id,std::move(theirs));}}
    if(id<0){CloseHandle(from);CloseHandle(to);return -1;}
    join_pipes(std::move(mine),from,to,-1);return id;
}

// fdsan for socket descriptors (owned_files.cpp asks for non-file ids):
// false when the id is not a socket; *matched tells whether the expected tag held.
bool AndroDosSocketExchangeOwner(jint id,jlong expected,jlong replacement,bool* matched) {
    std::lock_guard<std::mutex> guard(table_lock);if(table.find(id)==table.end())return false;
    auto& owner=owners[id];*matched=owner==expected;if(*matched)owner=replacement;return true;
}
bool AndroDosSocketOwner(jint id,jlong* owner) {
    std::lock_guard<std::mutex> guard(table_lock);if(table.find(id)==table.end())return false;
    auto it=owners.find(id);*owner=it==owners.end()?0:it->second;return true;
}

// FileDispatcherImpl's I/O natives (owned_files.cpp) on a number that is not an owned file:
// a socket or pipe end of this table. Returns bytes, 0 at end of stream, -errno; -EBADF when
// the number is not one of this table's.
long long AndroDosSocketTransfer(jint id,char* data,int count,bool write) {
    auto s=find(id);SOCKET handle=s?s->handle.load():INVALID_SOCKET;
    if(!s || (handle==INVALID_SOCKET && !s->in_process()))return -kEBADF;
    return transfer(*s,handle,data,count,write);
}
long long AndroDosSocketTransferVector(jint id,jlong address,jint count,bool write) {
    auto s=find(id);SOCKET handle=s?s->handle.load():INVALID_SOCKET;
    if(!s || (handle==INVALID_SOCKET && !s->in_process()))return -kEBADF;
    return vector_transfer(*s,handle,address,count,write,false);
}
// What a MessageQueue's descriptor listeners ask (framework_queue.cpp, in the VM's module).
// `event` is set at every change of a pipe from here on; null: none any more. The runtime's AF_UNIX sockets have
// a watch of their own (adr_bionic::watch_readiness); a socket of the network has none.
extern "C" __attribute__((visibility("default"))) void AndroDosGuestWatchDescriptors(HANDLE event){descriptor_watch=event;}
// The poll bits of a descriptor now, of `wanted` and those poll always tells; *asked: nothing tells of its changes, it is
// to be asked again. -EBADF: not a number of this table (a file's, which epoll does not take either, or a closed one's).
extern "C" __attribute__((visibility("default"))) int AndroDosGuestDescriptorEvents(jint id,int wanted,int* asked) {
    *asked=0;const auto s=find(id);const SOCKET handle=s?s->handle.load():INVALID_SOCKET;
    if(!s || (handle==INVALID_SOCKET && !s->in_process()))return -kEBADF;
    if(s->in_process())return static_cast<uint16_t>(end_events(*s,static_cast<jshort>(wanted)));
    *asked=1;WSAPOLLFD one{handle,0,0};
    if(wanted&kPOLLIN)one.events|=POLLRDNORM;
    if(wanted&kPOLLOUT)one.events|=POLLWRNORM;
    if(WSAPoll(&one,1,0)<=0)return 0;
    return ((one.revents&(POLLRDNORM|POLLRDBAND))?kPOLLIN:0)|((one.revents&POLLWRNORM)?kPOLLOUT:0)|((one.revents&POLLERR)?kPOLLERR:0)
        |((one.revents&POLLHUP)?kPOLLHUP:0)|((one.revents&POLLNVAL)?kPOLLNVAL:0);
}
// A descriptor that is answered later, once and from any thread (a query of DnsResolver, connectivity_host.cpp):
// it can be read when the answer is there, and ends after it. -errno.
extern "C" __attribute__((visibility("default"))) jint AndroDosGuestOpenAnswer(void** end) {
    try {
        auto pipe=std::make_shared<Local>();auto keeps=std::make_unique<std::shared_ptr<Local>>(pipe);
        auto s=std::make_shared<Socket>();s->family=AF_UNIX;s->local=std::move(pipe);
        std::lock_guard<std::mutex> guard(table_lock);if(table.size()>=kMaxSockets)return -kEMFILE;
        const jint id=next_id++;table.emplace(id,std::move(s));*end=keeps.release();return id;
    } catch(const std::bad_alloc&) {return -kENOMEM;}
}
extern "C" __attribute__((visibility("default"))) void AndroDosGuestAnswer(void* end,const char* data,size_t size) {
    const std::unique_ptr<std::shared_ptr<Local>> keeps(static_cast<std::shared_ptr<Local>*>(end));Local& pipe=**keeps;
    {std::lock_guard<std::mutex> guard(pipe.lock);
     if(!pipe.closed[0])try{pipe.data[0].assign(data,size);}catch(const std::bad_alloc&){}
     pipe.closed[1]=true;}
    local_changed(pipe);
}
// Reads until `size` bytes are there or the stream ends: their number, or -errno.
extern "C" __attribute__((visibility("default"))) int AndroDosGuestReadDescriptor(jint id,char* data,int size) {
    int done=0;
    while(done<size) {
        const auto n=AndroDosSocketTransfer(id,data+done,size-done,false);
        if(n<0)return static_cast<int>(n);
        if(!n)break;
        done+=static_cast<int>(n);
    }
    return done;
}
// FileDispatcherImpl.preClose0 for a socket number: the number then names a closed stream end
// (as the original dup2s /dev/null over it) until close0, and the socket closes, so threads
// blocked on it return. False when the number is not a socket.
bool AndroDosSocketPreClose(jint id) {
    auto marker=std::make_shared<Socket>();marker->family=AF_UNIX;marker->local=std::make_shared<Local>();
    marker->local->closed[1]=true;marker->local->write_shut[0]=true;
    std::shared_ptr<Socket> replaced;
    {std::lock_guard<std::mutex> guard(table_lock);auto it=table.find(id);if(it==table.end())return false;replaced=it->second;it->second=marker;}
    release_unreferenced(std::move(replaced));
    return true;
}

void AndroDosRegisterOwnedSockets(JNIEnv* env) {
    WSADATA data{};WSAStartup(MAKEWORD(2,2),&data);
    jniRegisterNativeMethods(env,"libcore/io/Linux",linux_methods,NELEM(linux_methods));
    JNINativeMethod input[]={MAKE_JNI_NATIVE_METHOD("socketRead0","(Ljava/io/FileDescriptor;[BIII)I",SocketInputStream_socketRead0)};
    jniRegisterNativeMethods(env,"java/net/SocketInputStream",input,NELEM(input));
    JNINativeMethod output[]={MAKE_JNI_NATIVE_METHOD("socketWrite0","(Ljava/io/FileDescriptor;[BII)V",SocketOutputStream_socketWrite0)};
    jniRegisterNativeMethods(env,"java/net/SocketOutputStream",output,NELEM(output));
    JNINativeMethod descriptor[]={MAKE_JNI_NATIVE_METHOD("isSocket","(I)Z",FileDescriptor_isSocket)};
    jniRegisterNativeMethods(env,"java/io/FileDescriptor",descriptor,NELEM(descriptor));
    JNINativeMethod io[]={MAKE_JNI_NATIVE_METHOD("makePipe","(Z)J",IOUtil_makePipe),MAKE_JNI_NATIVE_METHOD("drain","(I)Z",IOUtil_drain),
        MAKE_JNI_NATIVE_METHOD("configureBlocking","(Ljava/io/FileDescriptor;Z)V",IOUtil_configureBlocking)};
    jniRegisterNativeMethods(env,"sun/nio/ch/IOUtil",io,NELEM(io));
    JNINativeMethod poll[]={MAKE_JNI_NATIVE_METHOD("poll0","(JIJ)I",PollArrayWrapper_poll0),MAKE_JNI_NATIVE_METHOD("interrupt","(I)V",PollArrayWrapper_interrupt)};
    jniRegisterNativeMethods(env,"sun/nio/ch/PollArrayWrapper",poll,NELEM(poll));
    JNINativeMethod net[]={
        MAKE_JNI_NATIVE_METHOD("isIPv6Available0","()Z",Net_isIPv6Available0),
        MAKE_JNI_NATIVE_METHOD("isExclusiveBindAvailable","()I",Net_isExclusiveBindAvailable),
        MAKE_JNI_NATIVE_METHOD("canIPv6SocketJoinIPv4Group0","()Z",Net_canIPv6SocketJoinIPv4Group0),
        MAKE_JNI_NATIVE_METHOD("canJoin6WithIPv4Group0","()Z",Net_canJoin6WithIPv4Group0),
        MAKE_JNI_NATIVE_METHOD("socket0","(ZZZZ)I",Net_socket0),
        MAKE_JNI_NATIVE_METHOD("bind0","(Ljava/io/FileDescriptor;ZZLjava/net/InetAddress;I)V",Net_bind0),
        MAKE_JNI_NATIVE_METHOD("listen","(Ljava/io/FileDescriptor;I)V",Net_listen),
        MAKE_JNI_NATIVE_METHOD("connect0","(ZLjava/io/FileDescriptor;Ljava/net/InetAddress;I)I",Net_connect0),
        MAKE_JNI_NATIVE_METHOD("shutdown","(Ljava/io/FileDescriptor;I)V",Net_shutdown),
        MAKE_JNI_NATIVE_METHOD("localPort","(Ljava/io/FileDescriptor;)I",Net_localPort),
        MAKE_JNI_NATIVE_METHOD("localInetAddress","(Ljava/io/FileDescriptor;)Ljava/net/InetAddress;",Net_localInetAddress),
        MAKE_JNI_NATIVE_METHOD("getIntOption0","(Ljava/io/FileDescriptor;ZII)I",Net_getIntOption0),
        MAKE_JNI_NATIVE_METHOD("setIntOption0","(Ljava/io/FileDescriptor;ZIIIZ)V",Net_setIntOption0),
        MAKE_JNI_NATIVE_METHOD("joinOrDrop4","(ZLjava/io/FileDescriptor;III)I",Net_joinOrDrop4),
        MAKE_JNI_NATIVE_METHOD("blockOrUnblock4","(ZLjava/io/FileDescriptor;III)I",Net_blockOrUnblock4),
        MAKE_JNI_NATIVE_METHOD("joinOrDrop6","(ZLjava/io/FileDescriptor;[BI[B)I",Net_joinOrDrop6),
        MAKE_JNI_NATIVE_METHOD("blockOrUnblock6","(ZLjava/io/FileDescriptor;[BI[B)I",Net_blockOrUnblock6),
        MAKE_JNI_NATIVE_METHOD("setInterface4","(Ljava/io/FileDescriptor;I)V",Net_setInterface4),
        MAKE_JNI_NATIVE_METHOD("getInterface4","(Ljava/io/FileDescriptor;)I",Net_getInterface4),
        MAKE_JNI_NATIVE_METHOD("setInterface6","(Ljava/io/FileDescriptor;I)V",Net_setInterface6),
        MAKE_JNI_NATIVE_METHOD("getInterface6","(Ljava/io/FileDescriptor;)I",Net_getInterface6),
        MAKE_JNI_NATIVE_METHOD("poll","(Ljava/io/FileDescriptor;IJ)I",Net_poll),
        MAKE_JNI_NATIVE_METHOD("pollinValue","()S",Net_pollinValue),
        MAKE_JNI_NATIVE_METHOD("polloutValue","()S",Net_polloutValue),
        MAKE_JNI_NATIVE_METHOD("pollhupValue","()S",Net_pollhupValue),
        MAKE_JNI_NATIVE_METHOD("pollerrValue","()S",Net_pollerrValue),
        MAKE_JNI_NATIVE_METHOD("pollnvalValue","()S",Net_pollnvalValue),
        MAKE_JNI_NATIVE_METHOD("pollconnValue","()S",Net_pollconnValue)};
    jniRegisterNativeMethods(env,"sun/nio/ch/Net",net,NELEM(net));
    JNINativeMethod channel[]={MAKE_JNI_NATIVE_METHOD("checkConnect","(Ljava/io/FileDescriptor;ZZ)I",SocketChannelImpl_checkConnect),
        MAKE_JNI_NATIVE_METHOD("sendOutOfBandData","(Ljava/io/FileDescriptor;B)I",SocketChannelImpl_sendOutOfBandData)};
    jniRegisterNativeMethods(env,"sun/nio/ch/SocketChannelImpl",channel,NELEM(channel));
    JNINativeMethod server[]={MAKE_JNI_NATIVE_METHOD("initIDs","()V",ServerSocketChannelImpl_initIDs),
        MAKE_JNI_NATIVE_METHOD("accept0","(Ljava/io/FileDescriptor;Ljava/io/FileDescriptor;[Ljava/net/InetSocketAddress;)I",ServerSocketChannelImpl_accept0)};
    jniRegisterNativeMethods(env,"sun/nio/ch/ServerSocketChannelImpl",server,NELEM(server));
    JNINativeMethod datagram[]={MAKE_JNI_NATIVE_METHOD("initIDs","()V",DatagramChannelImpl_initIDs),
        MAKE_JNI_NATIVE_METHOD("disconnect0","(Ljava/io/FileDescriptor;Z)V",DatagramChannelImpl_disconnect0),
        MAKE_JNI_NATIVE_METHOD("receive0","(Ljava/io/FileDescriptor;JIZ)I",DatagramChannelImpl_receive0),
        MAKE_JNI_NATIVE_METHOD("send0","(ZLjava/io/FileDescriptor;JILjava/net/InetAddress;I)I",DatagramChannelImpl_send0)};
    jniRegisterNativeMethods(env,"sun/nio/ch/DatagramChannelImpl",datagram,NELEM(datagram));
    JNINativeMethod dispatcher[]={MAKE_JNI_NATIVE_METHOD("read0","(Ljava/io/FileDescriptor;JI)I",DatagramDispatcher_read0),
        MAKE_JNI_NATIVE_METHOD("readv0","(Ljava/io/FileDescriptor;JI)J",DatagramDispatcher_readv0),
        MAKE_JNI_NATIVE_METHOD("write0","(Ljava/io/FileDescriptor;JI)I",DatagramDispatcher_write0),
        MAKE_JNI_NATIVE_METHOD("writev0","(Ljava/io/FileDescriptor;JI)J",DatagramDispatcher_writev0)};
    jniRegisterNativeMethods(env,"sun/nio/ch/DatagramDispatcher",dispatcher,NELEM(dispatcher));
}
