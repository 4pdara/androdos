// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Sockets of the hosted libcore service (A7) over Winsock: the libcore.io.Linux
// socket calls IoBridge, PlainSocketImpl and InetAddress use (socket, connect,
// bind, listen, accept, sendto, recvfrom, shutdown, poll, socket options,
// fcntl/ioctl for non-blocking connects and available(), getsockname,
// getpeername, android_getaddrinfo, getnameinfo, inet_pton), the OpenJDK
// socket stream natives (SocketInputStream.socketRead0,
// SocketOutputStream.socketWrite0) and FileDescriptor.isSocket. socketpair
// (AF_UNIX stream pairs, in process) and dup2 over socket numbers give
// PlainSocketImpl its close marker.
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
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

bool AndroDosFileFcntl(jint,jint,jint*,int*);  // owned_files.cpp
namespace {
#define ADR_OS_CONSTANT(name,value) constexpr jint k##name=value;
#include "os-constants.inc"
#undef ADR_OS_CONSTANT
// Linux MSG_DONTWAIT and MSG_NOSIGNAL (not in OsConstants).
constexpr jint kLinuxMsgDontWait=0x40,kLinuxMsgNoSignal=0x4000;

// A connected UNIX-domain stream pair (socketpair): Winsock has none, so both
// ends live in this process. data[i] holds what end i reads.
struct Local {
    std::mutex lock;std::condition_variable changed;
    std::string data[2];bool read_shut[2]{},write_shut[2]{},closed[2]{};
    static constexpr size_t kCapacity=262144;
};
struct Socket {
    std::atomic<SOCKET> handle{INVALID_SOCKET};
    int family=AF_INET;
    std::atomic<bool> nonblocking{false};
    std::shared_ptr<Local> local;int side=0;  // socketpair ends
    void close_local() {
        if(!local)return;
        {std::lock_guard<std::mutex> guard(local->lock);local->closed[side]=true;}
        local->changed.notify_all();
    }
    ~Socket(){SOCKET s=handle.exchange(INVALID_SOCKET);if(s!=INVALID_SOCKET)closesocket(s);close_local();}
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
    if(!s || (handle==INVALID_SOCKET && !s->local)){adr_java::errno_exception(env,operation,kEBADF);return nullptr;}
    return s;
}
// socketpair ends: reads wait for data or end of stream, writes go to the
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
    if(!peek){l.data[me].erase(0,static_cast<size_t>(n));guard.unlock();l.changed.notify_all();}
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
    l.data[peer].append(data,static_cast<size_t>(n));guard.unlock();l.changed.notify_all();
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
// Closes a socket no descriptor number refers to any more (dup2 can make
// several numbers share one): threads blocked on it return.
void release_unreferenced(const std::shared_ptr<Socket>& s) {
    {std::lock_guard<std::mutex> guard(table_lock);for(auto& [id,other]:table)if(other==s)return;}
    SOCKET handle=s->handle.exchange(INVALID_SOCKET);if(handle!=INVALID_SOCKET)closesocket(handle);
    s->close_local();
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

// libcore.io.Linux
jobject Linux_socket(JNIEnv* env,jobject,jint domain,jint type,jint protocol) {
    int family;
    if(domain==kAF_INET)family=AF_INET;else if(domain==kAF_INET6)family=AF_INET6;
    else{adr_java::errno_exception(env,"socket",kEAFNOSUPPORT);return nullptr;}
    const bool nonblocking=(type&kSOCK_NONBLOCK)!=0;const jint kind=type&~(kSOCK_NONBLOCK|kSOCK_CLOEXEC);
    int windows_type;
    if(kind==kSOCK_STREAM)windows_type=SOCK_STREAM;else if(kind==kSOCK_DGRAM)windows_type=SOCK_DGRAM;
    else{adr_java::errno_exception(env,"socket",kEPROTONOSUPPORT);return nullptr;}
    SOCKET handle=WSASocketW(family,windows_type,protocol,nullptr,0,WSA_FLAG_OVERLAPPED|WSA_FLAG_NO_HANDLE_INHERIT);
    if(handle==INVALID_SOCKET){wsa_exception(env,"socket");return nullptr;}
    auto s=std::make_shared<Socket>();s->handle=handle;s->family=family;
    if(family==AF_INET6){DWORD off=0;setsockopt(handle,IPPROTO_IPV6,IPV6_V6ONLY,reinterpret_cast<const char*>(&off),sizeof(off));}
    if(nonblocking){u_long on=1;ioctlsocket(handle,FIONBIO,&on);s->nonblocking=true;}
    return new_descriptor(env,std::move(s));
}
void connect_to(JNIEnv* env,jobject fd,const sockaddr_storage& ss,int length,SOCKET handle,const std::shared_ptr<Socket>& s) {
    if(connect(handle,reinterpret_cast<const sockaddr*>(&ss),length)==0)return;
    const int error=WSAGetLastError();
    // A non-blocking connect is in progress, as Linux reports it.
    if(error==WSAEWOULDBLOCK && s->nonblocking){adr_java::errno_exception(env,"connect",kEINPROGRESS);return;}
    adr_java::errno_exception(env,"connect",linux_errno(error));(void)fd;
}
void Linux_connect(JNIEnv* env,jobject,jobject fd,jobject address,jint port) {
    SOCKET handle;auto s=lookup(env,fd,"connect",handle);if(!s)return;
    sockaddr_storage ss;int length=0;if(!to_sockaddr(env,address,port,s->family,ss,length))return;
    connect_to(env,fd,ss,length,handle,s);
}
void Linux_connectSocketAddress(JNIEnv* env,jobject,jobject fd,jobject address) {
    SOCKET handle;auto s=lookup(env,fd,"connect",handle);if(!s)return;
    sockaddr_storage ss;int length=0;if(!socket_address(env,address,s->family,ss,length))return;
    connect_to(env,fd,ss,length,handle,s);
}
void Linux_bind(JNIEnv* env,jobject,jobject fd,jobject address,jint port) {
    SOCKET handle;auto s=lookup(env,fd,"bind",handle);if(!s)return;
    sockaddr_storage ss;int length=0;if(!to_sockaddr(env,address,port,s->family,ss,length))return;
    if(bind(handle,reinterpret_cast<const sockaddr*>(&ss),length)!=0)wsa_exception(env,"bind");
}
void Linux_bindSocketAddress(JNIEnv* env,jobject,jobject fd,jobject address) {
    SOCKET handle;auto s=lookup(env,fd,"bind",handle);if(!s)return;
    sockaddr_storage ss;int length=0;if(!socket_address(env,address,s->family,ss,length))return;
    if(bind(handle,reinterpret_cast<const sockaddr*>(&ss),length)!=0)wsa_exception(env,"bind");
}
void Linux_listen(JNIEnv* env,jobject,jobject fd,jint backlog) {
    SOCKET handle;auto s=lookup(env,fd,"listen",handle);if(!s)return;
    if(listen(handle,backlog)!=0)wsa_exception(env,"listen");
}
jobject Linux_accept(JNIEnv* env,jobject,jobject fd,jobject peer) {
    SOCKET handle;auto s=lookup(env,fd,"accept",handle);if(!s)return nullptr;
    sockaddr_storage ss{};int length=sizeof(ss);
    SOCKET accepted=accept(handle,reinterpret_cast<sockaddr*>(&ss),&length);
    if(accepted==INVALID_SOCKET){wsa_exception(env,"accept");return nullptr;}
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
    if(s->local) {
        if(to){adr_java::errno_exception(env,"sendto",kEISCONN);return -1;}
        const int n=local_write(*s,reinterpret_cast<const char*>(bytes.get())+offset,count,s->nonblocking || (flags&kLinuxMsgDontWait));
        if(n<0){adr_java::errno_exception(env,"sendto",-n);return -1;}
        return n;
    }
    if(would_block(handle,flags,POLLWRNORM)){adr_java::errno_exception(env,"sendto",kEAGAIN);return -1;}
    const char* data=reinterpret_cast<const char*>(bytes.get())+offset;
    const int sent=to?sendto(handle,data,count,windows_flags(flags),reinterpret_cast<const sockaddr*>(to),length)
                     :send(handle,data,count,windows_flags(flags));
    if(sent==SOCKET_ERROR){wsa_exception(env,"sendto");return -1;}
    return sent;
}
jint Linux_sendtoBytes(JNIEnv* env,jobject,jobject fd,jobject buffer,jint offset,jint count,jint flags,jobject address,jint port) {
    (void)kLinuxMsgNoSignal;
    if(!address)return send_bytes(env,fd,buffer,offset,count,flags,nullptr,0);
    SOCKET handle;auto s=lookup(env,fd,"sendto",handle);if(!s)return -1;
    sockaddr_storage ss;int length=0;if(!to_sockaddr(env,address,port,s->family,ss,length))return -1;
    return send_bytes(env,fd,buffer,offset,count,flags,&ss,length);
}
jint Linux_sendtoBytesSocketAddress(JNIEnv* env,jobject,jobject fd,jobject buffer,jint offset,jint count,jint flags,jobject address) {
    if(!address)return send_bytes(env,fd,buffer,offset,count,flags,nullptr,0);
    SOCKET handle;auto s=lookup(env,fd,"sendto",handle);if(!s)return -1;
    sockaddr_storage ss;int length=0;if(!socket_address(env,address,s->family,ss,length))return -1;
    return send_bytes(env,fd,buffer,offset,count,flags,&ss,length);
}
jint Linux_recvfromBytes(JNIEnv* env,jobject,jobject fd,jobject buffer,jint offset,jint count,jint flags,jobject source) {
    SOCKET handle;auto s=lookup(env,fd,"recvfrom",handle);if(!s)return -1;
    ScopedBytesRW bytes(env,buffer);if(!bytes.get())return -1;
    if(s->local) {
        const int n=local_read(*s,reinterpret_cast<char*>(bytes.get())+offset,count,s->nonblocking || (flags&kLinuxMsgDontWait),(flags&kMSG_PEEK)!=0);
        if(n<0){adr_java::errno_exception(env,"recvfrom",-n);return -1;}
        return n;
    }
    if(would_block(handle,flags,POLLRDNORM)){adr_java::errno_exception(env,"recvfrom",kEAGAIN);return -1;}
    sockaddr_storage ss{};int length=sizeof(ss);
    char* data=reinterpret_cast<char*>(bytes.get())+offset;
    const int received=source?recvfrom(handle,data,count,windows_flags(flags),reinterpret_cast<sockaddr*>(&ss),&length)
                              :recv(handle,data,count,windows_flags(flags));
    if(received==SOCKET_ERROR){wsa_exception(env,"recvfrom");return -1;}
    if(source && length>0)fill_socket_address(env,source,reinterpret_cast<const sockaddr*>(&ss));
    return received;
}
void Linux_shutdown(JNIEnv* env,jobject,jobject fd,jint how) {
    SOCKET handle;auto s=lookup(env,fd,"shutdown",handle);if(!s)return;
    if(s->local) {
        {std::lock_guard<std::mutex> guard(s->local->lock);
         if(how!=kSHUT_WR)s->local->read_shut[s->side]=true;
         if(how!=kSHUT_RD)s->local->write_shut[s->side]=true;}
        s->local->changed.notify_all();return;
    }
    const int windows=how==kSHUT_RD?SD_RECEIVE:how==kSHUT_WR?SD_SEND:SD_BOTH;
    if(shutdown(handle,windows)!=0)wsa_exception(env,"shutdown");
}
jobject Linux_getsockname(JNIEnv* env,jobject,jobject fd) {
    SOCKET handle;auto s=lookup(env,fd,"getsockname",handle);if(!s)return nullptr;
    sockaddr_storage ss{};int length=sizeof(ss);
    if(getsockname(handle,reinterpret_cast<sockaddr*>(&ss),&length)!=0){wsa_exception(env,"getsockname");return nullptr;}
    return to_socket_address(env,reinterpret_cast<const sockaddr*>(&ss));
}
jobject Linux_getpeername(JNIEnv* env,jobject,jobject fd) {
    SOCKET handle;auto s=lookup(env,fd,"getpeername",handle);if(!s)return nullptr;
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
    if(level==kIPPROTO_IP){out_level=IPPROTO_IP;if(option==kIP_TOS)out_option=IP_TOS;else if(option==kIP_TTL)out_option=IP_TTL;else return false;return true;}
    if(level==kIPPROTO_IPV6) {
        out_level=IPPROTO_IPV6;
        if(option==kIPV6_V6ONLY)out_option=IPV6_V6ONLY;else if(option==kIPV6_UNICAST_HOPS)out_option=IPV6_UNICAST_HOPS;
        else if(option==kIPV6_TCLASS)out_option=IPV6_TCLASS;else return false;
        return true;
    }
    return false;
}
jint Linux_getsockoptInt(JNIEnv* env,jobject,jobject fd,jint level,jint option) {
    SOCKET handle;auto s=lookup(env,fd,"getsockopt",handle);if(!s)return 0;
    int wl,wo;if(!windows_option(level,option,wl,wo)){adr_java::errno_exception(env,"getsockopt",kENOPROTOOPT);return 0;}
    int value=0;int length=sizeof(value);
    if(getsockopt(handle,wl,wo,reinterpret_cast<char*>(&value),&length)!=0){wsa_exception(env,"getsockopt");return 0;}
    if(wl==SOL_SOCKET && wo==SO_ERROR)return value?linux_errno(value):0;
    if(wl==SOL_SOCKET && wo==SO_TYPE)return value==SOCK_STREAM?kSOCK_STREAM:value==SOCK_DGRAM?kSOCK_DGRAM:value;
    return value;
}
void Linux_setsockoptInt(JNIEnv* env,jobject,jobject fd,jint level,jint option,jint value) {
    SOCKET handle;auto s=lookup(env,fd,"setsockopt",handle);if(!s)return;
    int wl,wo;if(!windows_option(level,option,wl,wo)){adr_java::errno_exception(env,"setsockopt",kENOPROTOOPT);return;}
    if(setsockopt(handle,wl,wo,reinterpret_cast<const char*>(&value),sizeof(value))!=0)wsa_exception(env,"setsockopt");
}
jobject Linux_getsockoptLinger(JNIEnv* env,jobject,jobject fd,jint level,jint option) {
    SOCKET handle;auto s=lookup(env,fd,"getsockopt",handle);if(!s)return nullptr;
    if(level!=kSOL_SOCKET || option!=kSO_LINGER){adr_java::errno_exception(env,"getsockopt",kENOPROTOOPT);return nullptr;}
    linger l{};int length=sizeof(l);
    if(getsockopt(handle,SOL_SOCKET,SO_LINGER,reinterpret_cast<char*>(&l),&length)!=0){wsa_exception(env,"getsockopt");return nullptr;}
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
    if(setsockopt(handle,SOL_SOCKET,SO_LINGER,reinterpret_cast<const char*>(&l),sizeof(l))!=0)wsa_exception(env,"setsockopt");
}
// SO_RCVTIMEO/SO_SNDTIMEO: StructTimeval on Linux, milliseconds on Windows.
jobject Linux_getsockoptTimeval(JNIEnv* env,jobject,jobject fd,jint level,jint option) {
    SOCKET handle;auto s=lookup(env,fd,"getsockopt",handle);if(!s)return nullptr;
    int wl,wo;if(level!=kSOL_SOCKET || !windows_option(level,option,wl,wo) || (wo!=SO_RCVTIMEO && wo!=SO_SNDTIMEO)){adr_java::errno_exception(env,"getsockopt",kENOPROTOOPT);return nullptr;}
    DWORD millis=0;int length=sizeof(millis);
    if(getsockopt(handle,wl,wo,reinterpret_cast<char*>(&millis),&length)!=0){wsa_exception(env,"getsockopt");return nullptr;}
    auto type=env->FindClass("android/system/StructTimeval");auto from=env->GetStaticMethodID(type,"fromMillis","(J)Landroid/system/StructTimeval;");
    jobject result=from?env->CallStaticObjectMethod(type,from,static_cast<jlong>(millis)):nullptr;env->DeleteLocalRef(type);return result;
}
void Linux_setsockoptTimeval(JNIEnv* env,jobject,jobject fd,jint level,jint option,jobject value) {
    SOCKET handle;auto s=lookup(env,fd,"setsockopt",handle);if(!s)return;
    int wl,wo;if(level!=kSOL_SOCKET || !value || !windows_option(level,option,wl,wo) || (wo!=SO_RCVTIMEO && wo!=SO_SNDTIMEO)){adr_java::errno_exception(env,"setsockopt",kENOPROTOOPT);return;}
    auto type=env->GetObjectClass(value);auto to=env->GetMethodID(type,"toMillis","()J");env->DeleteLocalRef(type);if(!to)return;
    const DWORD millis=static_cast<DWORD>(env->CallLongMethod(value,to));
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
        if(s->local){s->nonblocking=on!=0;return 0;}
        if(ioctlsocket(handle,FIONBIO,&on)!=0){wsa_exception(env,"fcntl");return -1;}
        s->nonblocking=on!=0;return 0;
    }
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
        if(s && s->local){locals.push_back({i,{s,events}});env->SetShortField(item,revents_field,0);}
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
            const jshort out=local_events(*entry.first,entry.second);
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
    ADDRINFOW* list=nullptr;
    const int rc=GetAddrInfoW(name.c_str(),nullptr,&wanted,&list);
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
    if(s && s->local) {
        if(length<=0)return 0;
        std::vector<char> buffer(static_cast<size_t>(std::min<jint>(length,65536)));
        const int n=local_read(*s,buffer.data(),static_cast<int>(buffer.size()),false,false,timeout);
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
    if(received==0)return -1;
    if(received==SOCKET_ERROR) {
        const int error=WSAGetLastError();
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
    if(!s || (handle==INVALID_SOCKET && !s->local)){socket_exception(env,"java/net/SocketException","Socket closed");return;}
    std::vector<char> buffer(static_cast<size_t>(std::max<jint>(length,0)));
    if(length>0)env->GetByteArrayRegion(data,offset,length,reinterpret_cast<jbyte*>(buffer.data()));
    if(s->local) {
        for(size_t done=0;done<buffer.size();) {
            const int n=local_write(*s,buffer.data()+done,static_cast<int>(buffer.size()-done),false);
            if(n<0){socket_exception(env,"java/net/SocketException",n==-kEPIPE?"Broken pipe":"Socket closed");return;}
            done+=static_cast<size_t>(n);
        }
        return;
    }
    for(size_t done=0;done<buffer.size();) {
        const int sent=send(handle,buffer.data()+done,static_cast<int>(buffer.size()-done),0);
        if(sent==SOCKET_ERROR) {
            const int error=WSAGetLastError();
            if(error==WSAECONNRESET || error==WSAECONNABORTED || error==WSAESHUTDOWN)socket_exception(env,"java/net/SocketException","Broken pipe");
            else socket_exception(env,"java/net/SocketException","Write failed");
            return;
        }
        done+=static_cast<size_t>(sent);
    }
}
// socketpair(AF_UNIX, SOCK_STREAM): two connected in-process stream ends.
// PlainSocketImpl closes a socket by dup2-ing such an end over it (the
// "marker" keeps the number valid until every thread is done with it).
void Linux_socketpair(JNIEnv* env,jobject,jint domain,jint type,jint protocol,jobject fd1,jobject fd2) {
    if(domain!=kAF_UNIX){adr_java::errno_exception(env,"socketpair",kEAFNOSUPPORT);return;}
    if((type&~(kSOCK_NONBLOCK|kSOCK_CLOEXEC))!=kSOCK_STREAM || protocol!=0){adr_java::errno_exception(env,"socketpair",kEOPNOTSUPP);return;}
    if(!fd1 || !fd2){jniThrowNullPointerException(env,"file descriptor");return;}
    auto pair=std::make_shared<Local>();std::shared_ptr<Socket> ends[2];
    for(int i=0;i<2;++i){ends[i]=std::make_shared<Socket>();ends[i]->family=AF_UNIX;ends[i]->local=pair;ends[i]->side=i;ends[i]->nonblocking=(type&kSOCK_NONBLOCK)!=0;}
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
    if(replaced && replaced!=s)release_unreferenced(replaced);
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
    if(s.local)return write?local_write(s,data,count,s.nonblocking):local_read(s,data,count,s.nonblocking,false);
    const int n=write?send(handle,data,count,0):recv(handle,data,count,0);
    if(n!=SOCKET_ERROR)return n;
    const int error=WSAGetLastError();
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
    if(!s || (handle==INVALID_SOCKET && !s->local)){io_exception(env,"java/io/IOException",kEBADF);return nullptr;}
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
    auto s=find(fd);if(!s || !s->local){io_exception(env,"java/io/IOException",kEBADF);return JNI_FALSE;}
    char buffer[128];int total=0;
    for(;;) {
        const int n=local_read(*s,buffer,sizeof(buffer),true,false);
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
    if(!s->local && handle!=INVALID_SOCKET){u_long on=blocking?0:1;if(ioctlsocket(handle,FIONBIO,&on)!=0){io_exception(env,"java/io/IOException",linux_errno(WSAGetLastError()));return;}}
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
        if(s && s->local)locals.push_back({i,s,events});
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
            const jshort out=local_events(*item.socket,item.events);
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
    const int n=s && s->local?local_write(*s,&one,1,true):-kEBADF;
    if(n<0 && n!=-kEAGAIN)io_exception(env,"java/io/IOException",-n);  // a full pipe already wakes the selector
}
// Net
jboolean Net_isIPv6Available0(JNIEnv*,jclass){return JNI_TRUE;}  // dual-stack Winsock sockets
jint Net_isExclusiveBindAvailable(JNIEnv*,jclass){return -1;}     // as on Linux: no exclusive bind option
jboolean Net_canIPv6SocketJoinIPv4Group0(JNIEnv*,jclass){return JNI_FALSE;}  // no multicast groups in this profile
jboolean Net_canJoin6WithIPv4Group0(JNIEnv*,jclass){return JNI_FALSE;}
jint Net_socket0(JNIEnv* env,jclass,jboolean prefer_ipv6,jboolean stream,jboolean,jboolean) {
    // SO_REUSEADDR (reuse) is not set: Winsock's SO_REUSEADDR would let another socket take a
    // bound port, which Linux's never does; Winsock already binds as Linux does with it.
    const int family=prefer_ipv6?AF_INET6:AF_INET;
    SOCKET handle=WSASocketW(family,stream?SOCK_STREAM:SOCK_DGRAM,0,nullptr,0,WSA_FLAG_OVERLAPPED|WSA_FLAG_NO_HANDLE_INHERIT);
    if(handle==INVALID_SOCKET){io_exception(env,"java/net/SocketException",linux_errno(WSAGetLastError()));return -1;}
    if(family==AF_INET6){DWORD off=0;setsockopt(handle,IPPROTO_IPV6,IPV6_V6ONLY,reinterpret_cast<const char*>(&off),sizeof(off));}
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
    if(connect(handle,reinterpret_cast<const sockaddr*>(&ss),length)==0)return 1;
    const int error=WSAGetLastError();
    if(error==WSAEWOULDBLOCK || error==WSAEINPROGRESS)return kIosUnavailable;
    if(error==WSAEINTR)return kIosInterrupted;
    return socket_error(env,linux_errno(error));
}
void Net_shutdown(JNIEnv* env,jclass,jobject fd,jint how) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return;
    if(s->local) {
        {std::lock_guard<std::mutex> guard(s->local->lock);
         if(how!=1)s->local->read_shut[s->side]=true;
         if(how!=0)s->local->write_shut[s->side]=true;}
        s->local->changed.notify_all();return;
    }
    const int windows=how==0?SD_RECEIVE:how==1?SD_SEND:SD_BOTH;
    if(shutdown(handle,windows)!=0 && WSAGetLastError()!=WSAENOTCONN)socket_error(env,linux_errno(WSAGetLastError()));
}
bool local_name(JNIEnv* env,jobject fd,sockaddr_storage& ss) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return false;
    int length=sizeof(ss);std::memset(&ss,0,sizeof(ss));
    if(s->local || getsockname(handle,reinterpret_cast<sockaddr*>(&ss),&length)!=0) {
        io_exception(env,"java/io/IOException",s->local?kEOPNOTSUPP:linux_errno(WSAGetLastError()));return false;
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
    if(s->local || !windows_option(level,option,wl,wo)){io_exception(env,"java/net/SocketException",kENOPROTOOPT);return -1;}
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
    if(s->local || !windows_option(level,option,wl,wo)){io_exception(env,"java/net/SocketException",kENOPROTOOPT);return;}
    int result;
    if(wl==SOL_SOCKET && wo==SO_LINGER) {
        linger l{static_cast<u_short>(argument>=0),static_cast<u_short>(argument>=0?argument:0)};
        result=setsockopt(handle,SOL_SOCKET,SO_LINGER,reinterpret_cast<const char*>(&l),sizeof(l));
    } else if(wl==SOL_SOCKET && wo==SO_REUSEADDR)result=0;  // as Net_socket0: Linux's meaning is Winsock's default
    else result=setsockopt(handle,wl,wo,reinterpret_cast<const char*>(&argument),sizeof(argument));
    if(result!=0)io_exception(env,"java/net/SocketException",linux_errno(WSAGetLastError()));
}
// Multicast membership and interfaces are not part of this profile: the calls fail as on a
// kernel without multicast routing (ENOPROTOOPT; blockOrUnblock answers IOS_UNAVAILABLE as Net.c does).
jint Net_joinOrDrop4(JNIEnv* env,jclass,jboolean,jobject,jint,jint,jint){return socket_error(env,kENOPROTOOPT);}
jint Net_blockOrUnblock4(JNIEnv*,jclass,jboolean,jobject,jint,jint,jint){return kIosUnavailable;}
jint Net_joinOrDrop6(JNIEnv* env,jclass,jboolean,jobject,jbyteArray,jint,jbyteArray){return socket_error(env,kENOPROTOOPT);}
jint Net_blockOrUnblock6(JNIEnv*,jclass,jboolean,jobject,jbyteArray,jint,jbyteArray){return kIosUnavailable;}
void Net_setInterface4(JNIEnv* env,jclass,jobject,jint){io_exception(env,"java/net/SocketException",kENOPROTOOPT);}
jint Net_getInterface4(JNIEnv*,jclass,jobject){return 0;}  // INADDR_ANY: the default interface
void Net_setInterface6(JNIEnv* env,jclass,jobject,jint){io_exception(env,"java/net/SocketException",kENOPROTOOPT);}
jint Net_getInterface6(JNIEnv*,jclass,jobject){return 0;}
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
    if(s->local)return 1;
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
    if(s->local){io_exception(env,"java/io/IOException",kEOPNOTSUPP);return kIosThrown;}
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
    if(s->local){io_exception(env,"java/io/IOException",kEOPNOTSUPP);return;}
    // Winsock dissolves a datagram socket's association with a connect to the zero address
    // (Linux: AF_UNSPEC).
    sockaddr_storage none{};none.ss_family=static_cast<ADDRESS_FAMILY>(s->family);
    if(connect(handle,reinterpret_cast<const sockaddr*>(&none),s->family==AF_INET6?sizeof(sockaddr_in6):sizeof(sockaddr_in))!=0)
        socket_error(env,linux_errno(WSAGetLastError()));
}
jint DatagramChannelImpl_receive0(JNIEnv* env,jobject channel,jobject fd,jlong address,jint length,jboolean connected) {
    SOCKET handle;auto s=channel_socket(env,fd,handle);if(!s)return kIosThrown;
    if(s->local){io_exception(env,"java/io/IOException",kEOPNOTSUPP);return kIosThrown;}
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
    if(s->local){io_exception(env,"java/io/IOException",kEOPNOTSUPP);return kIosThrown;}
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

// Owned files' close, for a descriptor that is not a file: closes the socket
// (threads blocked on it return), true if it was one.
bool AndroDosCloseSocket(jint id) {
    std::shared_ptr<Socket> s;
    {std::lock_guard<std::mutex> guard(table_lock);auto it=table.find(id);if(it==table.end())return false;s=it->second;table.erase(it);owners.erase(id);}
    release_unreferenced(s);
    return true;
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
    if(!s || (handle==INVALID_SOCKET && !s->local))return -kEBADF;
    return transfer(*s,handle,data,count,write);
}
long long AndroDosSocketTransferVector(jint id,jlong address,jint count,bool write) {
    auto s=find(id);SOCKET handle=s?s->handle.load():INVALID_SOCKET;
    if(!s || (handle==INVALID_SOCKET && !s->local))return -kEBADF;
    return vector_transfer(*s,handle,address,count,write,false);
}
// FileDispatcherImpl.preClose0 for a socket number: the number then names a closed stream end
// (as the original dup2s /dev/null over it) until close0, and the socket closes, so threads
// blocked on it return. False when the number is not a socket.
bool AndroDosSocketPreClose(jint id) {
    auto marker=std::make_shared<Socket>();marker->family=AF_UNIX;marker->local=std::make_shared<Local>();
    marker->local->closed[1]=true;marker->local->write_shut[0]=true;
    std::shared_ptr<Socket> replaced;
    {std::lock_guard<std::mutex> guard(table_lock);auto it=table.find(id);if(it==table.end())return false;replaced=it->second;it->second=marker;}
    release_unreferenced(replaced);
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
