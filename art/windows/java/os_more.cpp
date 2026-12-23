// The rest of libcore.io.Linux (os_bootstrap.cpp, owned_files.cpp and
// owned_sockets.cpp hold the first part). A native no one registered ends an
// app with UnsatisfiedLinkError, an Error that apps do not catch; a phone
// answers each of these calls, with a result or with an ErrnoException. So
// each has an answer here: what Windows can give, what a phone tells an app
// that has no right to the call, or the errno of a device without the feature.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
// Without the COM headers that iphlpapi.h brings: they need user32's, which the build leaves out.
#include <iptypes.h>
#include <windows.h>
#include <jni.h>
#include <nativehelper/JNIHelp.h>
#include <nativehelper/jni_macros.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "windows_path.hpp"
#include "app_uid.h"
#include "guest_environment.hpp"

namespace {
#define ADR_OS_CONSTANT(name,value) [[maybe_unused]] constexpr jint k##name=value;
#include "os-constants.inc"
#undef ADR_OS_CONSTANT
const jint kApplicationUid=static_cast<jint>(AndroDosAppUid());  // as os_bootstrap.cpp

// A call refused with one errno, and one that succeeds and changes nothing;
// the arguments after the errno and the result are the call's parameter types.
#define REFUSED(name,code,result,...) \
    result refused_##name(JNIEnv* env,jobject __VA_OPT__(,) __VA_ARGS__) {adr_java::errno_exception(env,#name,code);return result();}
#define ACCEPTED(name,...) void accepted_##name(JNIEnv*,jobject,__VA_ARGS__) {}

// Methods of libcore.io.Linux itself, for the calls that are made of others.
jmethodID method(JNIEnv* env,jobject linux_,const char* name,const char* signature) {
    auto type=env->GetObjectClass(linux_);auto id=env->GetMethodID(type,name,signature);env->DeleteLocalRef(type);return id;
}
bool valid(JNIEnv* env,jobject linux_,jobject fd) {
    auto fstat=method(env,linux_,"fstat","(Ljava/io/FileDescriptor;)Landroid/system/StructStat;");if(!fstat)return false;
    auto stat=env->CallObjectMethod(linux_,fstat,fd);if(env->ExceptionCheck())return false;
    env->DeleteLocalRef(stat);return true;
}
jstring text(JNIEnv* env,const wchar_t* value,size_t length) {return env->NewString(reinterpret_cast<const jchar*>(value),static_cast<jsize>(length));}

// ---- identity: one app, one uid; an app may not change them ----
jint identity() {return kApplicationUid;}
jint parent() {return 1;}  // the zygote's place; the engine's Windows id is not the app's to know
jint Linux_getpgid(JNIEnv* env,jobject,jint pid) {
    const auto self=static_cast<jint>(GetCurrentProcessId());
    if(pid==0 || pid==self)return self;
    adr_java::errno_exception(env,"getpgid",kESRCH);return -1;
}
jobject Linux_getpwnam(JNIEnv* env,jobject self,jstring name) {
    if(!name){jniThrowNullPointerException(env,"name");return nullptr;}
    const char* value=env->GetStringUTFChars(name,nullptr);if(!value)return nullptr;
    const bool own=std::strcmp(value,"u0_a0")==0;env->ReleaseStringUTFChars(name,value);
    if(!own){adr_java::errno_exception(env,"getpwnam",kENOENT);return nullptr;}
    auto id=method(env,self,"getpwuid","(I)Landroid/system/StructPasswd;");
    return id?env->CallObjectMethod(self,id,kApplicationUid):nullptr;
}
std::atomic<jint> file_mask{077};
jint Linux_umaskImpl(JNIEnv*,jobject,jint mask) {return file_mask.exchange(mask&0777);}
// The limits of an app process on a device: no core dumps, 32768 descriptors.
jobject Linux_getrlimit(JNIEnv* env,jobject,jint resource) {
    if(resource<0 || resource>15){adr_java::errno_exception(env,"getrlimit",kEINVAL);return nullptr;}
    auto type=env->FindClass("android/system/StructRlimit");if(!type)return nullptr;
    auto constructor=env->GetMethodID(type,"<init>","(JJ)V");if(!constructor)return nullptr;
    const jlong unlimited=-1,limit=resource==7?32768:resource==4?0:resource==3?8LL*1024*1024:unlimited;
    return env->NewObject(type,constructor,limit,resource==4 || resource==3?unlimited:limit);
}
// An app signals itself (killProcess, crash handlers); there is no one else.
// Killing itself is how Android apps quit: the process ends as with
// System.exit(0) (framework_probe.cpp).
void app_ends_itself(int signal) {  // in the VM's module, which this one does not link
    using End=void (*)(int);
    HMODULE vm=GetModuleHandleW(L"AndroDosArtVm.dll");
    auto end=vm?reinterpret_cast<End>(reinterpret_cast<void*>(GetProcAddress(vm,"AndroDosArtVmAppEndsItself"))):nullptr;
    if(end)end(signal);
}
void Linux_kill(JNIEnv* env,jobject,jint pid,jint signal) {
    if(pid!=static_cast<jint>(GetCurrentProcessId())){adr_java::errno_exception(env,"kill",kESRCH);return;}
    if(signal<0 || signal>64){adr_java::errno_exception(env,"kill",kEINVAL);return;}
    if(signal==kSIGKILL || signal==kSIGTERM || signal==kSIGINT)app_ends_itself(signal);
    if(signal==kSIGABRT || signal==kSIGQUIT)TerminateProcess(GetCurrentProcess(),128+static_cast<UINT>(signal));
}
jobjectArray Linux_environ(JNIEnv* env,jobject) {
    const auto& api=adr_guest_environment::api();char** table=api.table?api.table():nullptr;
    jsize count=0;while(table && table[count])++count;
    auto type=env->FindClass("java/lang/String");if(!type)return nullptr;
    auto result=env->NewObjectArray(count,type,nullptr);if(!result)return nullptr;
    for(jsize i=0;i<count;++i) {
        const int size=MultiByteToWideChar(CP_UTF8,0,table[i],-1,nullptr,0);std::vector<wchar_t> wide(static_cast<size_t>(std::max(size,1)));
        MultiByteToWideChar(CP_UTF8,0,table[i],-1,wide.data(),size);
        auto value=text(env,wide.data(),static_cast<size_t>(std::max(size-1,0)));if(!value)return nullptr;
        env->SetObjectArrayElement(result,i,value);env->DeleteLocalRef(value);
    }
    return result;
}
jstring Linux_strsignal(JNIEnv* env,jobject,jint signal) {
    static constexpr const char* names[]={nullptr,"Hangup","Interrupt","Quit","Illegal instruction","Trap","Aborted","Bus error","Floating point exception",
        "Killed","User signal 1","Segmentation fault","User signal 2","Broken pipe","Alarm clock","Terminated","Stack fault","Child exited","Continue",
        "Stopped (signal)","Stopped","Stopped (tty input)","Stopped (tty output)","Urgent I/O condition","CPU time limit exceeded","File size limit exceeded",
        "Virtual timer expired","Profiling timer expired","Window size changed","I/O possible","Power failure","Bad system call"};
    if(signal>0 && signal<static_cast<jint>(sizeof(names)/sizeof(names[0])))return env->NewStringUTF(names[signal]);
    return env->NewStringUTF(("Unknown signal "+std::to_string(signal)).c_str());
}

// ---- files ----
// The guest file system has one link an app meets: /sdcard.
jstring Linux_realpath(JNIEnv* env,jobject self,jstring name) {
    if(!name){jniThrowNullPointerException(env,"path");return nullptr;}
    auto stat=method(env,self,"stat","(Ljava/lang/String;)Landroid/system/StructStat;");if(!stat)return nullptr;
    auto facts=env->CallObjectMethod(self,stat,name);if(env->ExceptionCheck())return nullptr;  // ENOENT and the like
    env->DeleteLocalRef(facts);
    const auto* chars=env->GetStringChars(name,nullptr);if(!chars)return nullptr;
    const std::wstring value(reinterpret_cast<const wchar_t*>(chars),static_cast<size_t>(env->GetStringLength(name)));env->ReleaseStringChars(name,chars);
    std::vector<std::wstring> parts;
    for(size_t at=0;at<=value.size();) {
        const size_t end=std::min(value.find(L'/',at),value.size());const auto part=value.substr(at,end-at);at=end+1;
        if(part==L".."){if(!parts.empty())parts.pop_back();}
        else if(!part.empty() && part!=L".")parts.push_back(part);
        if(parts.size()==1 && parts[0]==L"sdcard")parts={L"storage",L"emulated",L"0"};
    }
    std::wstring result;for(const auto& part:parts)result+=L"/"+part;
    if(result.empty())result=L"/";
    return text(env,result.data(),result.size());
}
jstring Linux_readlink(JNIEnv* env,jobject self,jstring name) {
    auto lstat=method(env,self,"lstat","(Ljava/lang/String;)Landroid/system/StructStat;");if(!lstat)return nullptr;
    auto facts=env->CallObjectMethod(self,lstat,name);if(env->ExceptionCheck())return nullptr;
    env->DeleteLocalRef(facts);adr_java::errno_exception(env,"readlink",kEINVAL);return nullptr;  // not a link
}
// Every file of the app is on the volume of its data.
jobject Linux_fstatvfs(JNIEnv* env,jobject self,jobject fd) {
    if(!valid(env,self,fd))return nullptr;
    auto statvfs=method(env,self,"statvfs","(Ljava/lang/String;)Landroid/system/StructStatVfs;");if(!statvfs)return nullptr;
    auto data=env->NewStringUTF("/data");return data?env->CallObjectMethod(self,statvfs,data):nullptr;
}
void Linux_fchmod(JNIEnv* env,jobject self,jobject fd,jint) {valid(env,self,fd);}
void Linux_fchown(JNIEnv* env,jobject self,jobject fd,jint uid,jint gid) {
    if(valid(env,self,fd) && ((uid!=-1 && uid!=kApplicationUid) || (gid!=-1 && gid!=kApplicationUid)))adr_java::errno_exception(env,"fchown",kEPERM);
}
void Linux_lchown(JNIEnv* env,jobject self,jstring name,jint uid,jint gid) {
    if(auto chown=method(env,self,"chown","(Ljava/lang/String;II)V"))env->CallVoidMethod(self,chown,name,uid,gid);
}
void Linux_posix_fallocate(JNIEnv* env,jobject self,jobject fd,jlong offset,jlong length) {
    if(offset<0 || length<=0 || offset>INT64_MAX-length){adr_java::errno_exception(env,"posix_fallocate",kEINVAL);return;}
    auto fstat=method(env,self,"fstat","(Ljava/io/FileDescriptor;)Landroid/system/StructStat;");if(!fstat)return;
    auto facts=env->CallObjectMethod(self,fstat,fd);if(env->ExceptionCheck())return;
    auto type=env->GetObjectClass(facts);auto size=env->GetFieldID(type,"st_size","J");if(!size)return;
    if(env->GetLongField(facts,size)>=offset+length)return;
    if(auto truncate=method(env,self,"ftruncate","(Ljava/io/FileDescriptor;J)V"))env->CallVoidMethod(self,truncate,fd,offset+length);
}
jobjectArray Linux_listxattr(JNIEnv* env,jobject self,jstring name) {
    auto stat=method(env,self,"stat","(Ljava/lang/String;)Landroid/system/StructStat;");if(!stat)return nullptr;
    auto facts=env->CallObjectMethod(self,stat,name);if(env->ExceptionCheck())return nullptr;env->DeleteLocalRef(facts);
    auto type=env->FindClass("java/lang/String");return type?env->NewObjectArray(0,type,nullptr):nullptr;
}
jboolean Linux_isatty(JNIEnv*,jobject,jobject) {return JNI_FALSE;}
jobject Linux_dup(JNIEnv* env,jobject self,jobject fd) {
    auto fcntl=method(env,self,"fcntlInt","(Ljava/io/FileDescriptor;II)I");if(!fcntl)return nullptr;
    const jint copy=env->CallIntMethod(self,fcntl,fd,kF_DUPFD_CLOEXEC,0);if(env->ExceptionCheck())return nullptr;
    auto type=env->FindClass("java/io/FileDescriptor");if(!type)return nullptr;
    auto constructor=env->GetMethodID(type,"<init>","()V"),set=env->GetMethodID(type,"setInt$","(I)V");if(!constructor || !set)return nullptr;
    auto result=env->NewObject(type,constructor);if(result)env->CallVoidMethod(result,set,copy);return result;
}
// pipe2 over the in-process stream pair of socketpair (owned_sockets.cpp):
// what is written to the second end is read from the first, and closing the
// second ends the reads.
jobjectArray Linux_pipe2(JNIEnv* env,jobject self,jint) {
    auto type=env->FindClass("java/io/FileDescriptor");if(!type)return nullptr;
    auto constructor=env->GetMethodID(type,"<init>","()V");if(!constructor)return nullptr;
    auto pair=method(env,self,"socketpair","(IIILjava/io/FileDescriptor;Ljava/io/FileDescriptor;)V");if(!pair)return nullptr;
    auto read=env->NewObject(type,constructor),write=read?env->NewObject(type,constructor):nullptr;if(!write)return nullptr;
    env->CallVoidMethod(self,pair,kAF_UNIX,kSOCK_STREAM,0,read,write);if(env->ExceptionCheck())return nullptr;
    auto result=env->NewObjectArray(2,type,read);if(result)env->SetObjectArrayElement(result,1,write);return result;
}
// readv and writev one buffer after the other, as far as they go.
jint vectored(JNIEnv* env,jobject self,const char* name,jobject fd,jobjectArray buffers,jintArray offsets,jintArray counts) {
    if(!buffers || !offsets || !counts){jniThrowNullPointerException(env,"buffers");return -1;}
    auto call=method(env,self,name,"(Ljava/io/FileDescriptor;Ljava/lang/Object;II)I");if(!call)return -1;
    const jsize size=env->GetArrayLength(buffers);jint done=0;
    if(env->GetArrayLength(offsets)<size || env->GetArrayLength(counts)<size){jniThrowException(env,"java/lang/ArrayIndexOutOfBoundsException","buffers");return -1;}
    for(jsize i=0;i<size;++i) {
        jint offset=0,count=0;env->GetIntArrayRegion(offsets,i,1,&offset);env->GetIntArrayRegion(counts,i,1,&count);
        auto buffer=env->GetObjectArrayElement(buffers,i);
        const jint moved=env->CallIntMethod(self,call,fd,buffer,offset,count);env->DeleteLocalRef(buffer);
        if(env->ExceptionCheck()){if(done>0)env->ExceptionClear();else return -1;return done;}
        if(moved<0)return done?done:moved;
        done+=moved;if(moved<count)break;
    }
    return done;
}
jint Linux_readv(JNIEnv* env,jobject self,jobject fd,jobjectArray b,jintArray o,jintArray c) {return vectored(env,self,"readBytes",fd,b,o,c);}
jint Linux_writev(JNIEnv* env,jobject self,jobject fd,jobjectArray b,jintArray o,jintArray c) {return vectored(env,self,"writeBytes",fd,b,o,c);}
jlong Linux_sendfile(JNIEnv* env,jobject self,jobject out,jobject in,jobject offset,jlong count) {
    if(count<0){adr_java::errno_exception(env,"sendfile",kEINVAL);return -1;}
    auto read=method(env,self,"readBytes","(Ljava/io/FileDescriptor;Ljava/lang/Object;II)I");
    auto pread=read?method(env,self,"preadBytes","(Ljava/io/FileDescriptor;Ljava/lang/Object;IIJ)I"):nullptr;
    auto write=pread?method(env,self,"writeBytes","(Ljava/io/FileDescriptor;Ljava/lang/Object;II)I"):nullptr;if(!write)return -1;
    jfieldID value=nullptr;jlong from=0;
    if(offset){auto type=env->GetObjectClass(offset);value=env->GetFieldID(type,"value","J");if(!value)return -1;from=env->GetLongField(offset,value);}
    constexpr jint kStep=256*1024;auto buffer=env->NewByteArray(kStep);if(!buffer)return -1;
    jlong done=0;
    while(done<count) {
        const jint want=static_cast<jint>(std::min<jlong>(kStep,count-done));
        const jint got=offset?env->CallIntMethod(self,pread,in,buffer,0,want,from+done):env->CallIntMethod(self,read,in,buffer,0,want);
        if(env->ExceptionCheck())return -1;
        if(got<=0)break;
        for(jint sent=0;sent<got;){const jint n=env->CallIntMethod(self,write,out,buffer,sent,got-sent);if(env->ExceptionCheck())return -1;sent+=n;}
        done+=got;
    }
    if(offset)env->SetLongField(offset,value,from+done);
    return done;
}
void Linux_msync(JNIEnv* env,jobject,jlong address,jlong length,jint) {
    if(!FlushViewOfFile(reinterpret_cast<const void*>(address),static_cast<SIZE_T>(length)))adr_java::errno_exception(env,"msync",adr_java::error(GetLastError()));
}

// ---- network interfaces: the loopback and the network the PC uses, under a phone's names ----
struct Address{int family=0;unsigned char bytes[16]{};int prefix=0;DWORD scope=0;};
struct Interface{const char* name;int index;int flags;int mtu;std::vector<Address> addresses;};
std::vector<Interface> interfaces() {
    using Query=ULONG(WINAPI*)(ULONG,ULONG,void*,IP_ADAPTER_ADDRESSES*,ULONG*);
    static const auto query=[]()->Query {
        HMODULE module=LoadLibraryExW(L"iphlpapi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        return module?reinterpret_cast<Query>(reinterpret_cast<void*>(GetProcAddress(module,"GetAdaptersAddresses"))):nullptr;
    }();
    // IFF_UP|IFF_LOOPBACK|IFF_RUNNING and IFF_UP|IFF_BROADCAST|IFF_RUNNING|IFF_MULTICAST
    std::vector<Interface> result;
    Interface loopback{"lo",1,0x1|0x8|0x40,65536,{}};
    loopback.addresses.push_back({AF_INET,{127,0,0,1},8,0});
    loopback.addresses.push_back({AF_INET6,{0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},128,0});
    result.push_back(loopback);
    ULONG size=64*1024;std::vector<unsigned char> memory(size);ULONG status=ERROR_NOT_SUPPORTED;
    const auto rows=[&]{return reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data());};
    for(int attempt=0;query && attempt<3;++attempt) {
        status=query(AF_UNSPEC,GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST|GAA_FLAG_SKIP_DNS_SERVER|GAA_FLAG_INCLUDE_GATEWAYS,nullptr,rows(),&size);
        if(status!=ERROR_BUFFER_OVERFLOW)break;
        memory.resize(size);
    }
    if(status!=ERROR_SUCCESS)return result;
    const IP_ADAPTER_ADDRESSES* best=nullptr;
    for(const auto* row=rows();row;row=row->Next)
        if(row->OperStatus==IfOperStatusUp && row->IfType!=IF_TYPE_SOFTWARE_LOOPBACK && row->FirstGatewayAddress && row->FirstUnicastAddress && (!best || row->Ipv4Metric<best->Ipv4Metric))best=row;
    if(!best)return result;
    Interface network{"wlan0",2,0x1|0x2|0x40|0x1000,static_cast<int>(std::min<ULONG>(best->Mtu,65535)),{}};
    for(const auto* row=best->FirstUnicastAddress;row;row=row->Next) {
        const auto* socket=row->Address.lpSockaddr;Address address{socket->sa_family,{},row->OnLinkPrefixLength,0};
        if(socket->sa_family==AF_INET)std::memcpy(address.bytes,&reinterpret_cast<const sockaddr_in*>(socket)->sin_addr,4);
        else if(socket->sa_family==AF_INET6){const auto* v6=reinterpret_cast<const sockaddr_in6*>(socket);std::memcpy(address.bytes,&v6->sin6_addr,16);address.scope=v6->sin6_scope_id?2:0;}
        else continue;
        network.addresses.push_back(address);
    }
    result.push_back(network);return result;
}
jobject inet_address(JNIEnv* env,const Address& address) {
    const jsize length=address.family==AF_INET?4:16;auto bytes=env->NewByteArray(length);if(!bytes)return nullptr;
    env->SetByteArrayRegion(bytes,0,length,reinterpret_cast<const jbyte*>(address.bytes));
    if(address.scope) {
        auto type=env->FindClass("java/net/Inet6Address");if(!type)return nullptr;
        auto make=env->GetStaticMethodID(type,"getByAddress","(Ljava/lang/String;[BI)Ljava/net/Inet6Address;");
        return make?env->CallStaticObjectMethod(type,make,nullptr,bytes,static_cast<jint>(address.scope)):nullptr;
    }
    auto type=env->FindClass("java/net/InetAddress");if(!type)return nullptr;
    auto make=env->GetStaticMethodID(type,"getByAddress","([B)Ljava/net/InetAddress;");
    return make?env->CallStaticObjectMethod(type,make,bytes):nullptr;
}
// Hardware addresses are not given to apps (as on Android 11 and later).
jobjectArray Linux_getifaddrs(JNIEnv* env,jobject) {
    auto type=env->FindClass("android/system/StructIfaddrs");if(!type)return nullptr;
    auto constructor=env->GetMethodID(type,"<init>","(Ljava/lang/String;ILjava/net/InetAddress;Ljava/net/InetAddress;Ljava/net/InetAddress;[B)V");if(!constructor)return nullptr;
    const auto all=interfaces();jsize count=0,at=0;for(const auto& row:all)count+=static_cast<jsize>(row.addresses.size());
    auto result=env->NewObjectArray(count,type,nullptr);if(!result)return nullptr;
    for(const auto& row:all)for(const auto& address:row.addresses) {
        if(env->PushLocalFrame(16)!=JNI_OK)return nullptr;
        Address mask{address.family,{},0,0},broadcast=address;const int bits=address.family==AF_INET?32:128;
        for(int bit=0;bit<bits;++bit)if(bit<address.prefix)mask.bytes[bit/8]|=static_cast<unsigned char>(0x80>>(bit%8));else broadcast.bytes[bit/8]|=static_cast<unsigned char>(0x80>>(bit%8));
        const bool has_broadcast=address.family==AF_INET && (row.flags&0x2);
        auto name=env->NewStringUTF(row.name);auto own=inet_address(env,address);auto net=own?inet_address(env,mask):nullptr;
        auto cast=net && has_broadcast?inet_address(env,broadcast):nullptr;
        auto entry=env->ExceptionCheck()?nullptr:env->NewObject(type,constructor,name,row.flags,own,net,cast,nullptr);
        if(entry)env->SetObjectArrayElement(result,at++,entry);
        env->PopLocalFrame(nullptr);if(env->ExceptionCheck())return nullptr;
    }
    return result;
}
const Interface* named(const std::vector<Interface>& all,JNIEnv* env,jstring name) {
    if(!name){jniThrowNullPointerException(env,"interface name");return nullptr;}
    const char* value=env->GetStringUTFChars(name,nullptr);if(!value)return nullptr;const Interface* found=nullptr;
    for(const auto& row:all)if(std::strcmp(row.name,value)==0)found=&row;
    env->ReleaseStringUTFChars(name,value);return found;
}
jstring Linux_if_indextoname(JNIEnv* env,jobject,jint index) {
    for(const auto& row:interfaces())if(row.index==index)return env->NewStringUTF(row.name);
    return nullptr;
}
jint Linux_if_nametoindex(JNIEnv* env,jobject,jstring name) {const auto all=interfaces();const auto* row=named(all,env,name);return row?row->index:0;}
jint Linux_ioctlFlags(JNIEnv* env,jobject,jobject,jstring name) {
    const auto all=interfaces();if(const auto* row=named(all,env,name))return row->flags;
    if(!env->ExceptionCheck())adr_java::errno_exception(env,"ioctl",kENODEV);
    return -1;
}
jint Linux_ioctlMTU(JNIEnv* env,jobject,jobject,jstring name) {
    const auto all=interfaces();if(const auto* row=named(all,env,name))return row->mtu;
    if(!env->ExceptionCheck())adr_java::errno_exception(env,"ioctl",kENODEV);
    return -1;
}

#define FD "Ljava/io/FileDescriptor;"
#define TEXT_ "Ljava/lang/String;"
REFUSED(setegid,kEPERM,void,jint)
REFUSED(seteuid,kEPERM,void,jint)
REFUSED(setgid,kEPERM,void,jint)
REFUSED(setuid,kEPERM,void,jint)
REFUSED(setpgid,kEPERM,void,jint,jint)
REFUSED(setregid,kEPERM,void,jint,jint)
REFUSED(setreuid,kEPERM,void,jint,jint)
REFUSED(setsid,kEPERM,jint)
REFUSED(capget,kEPERM,jobjectArray,jobject)
REFUSED(capset,kEPERM,void,jobject,jobjectArray)
REFUSED(execv,kEACCES,void,jstring,jobjectArray)
REFUSED(execve,kEACCES,void,jstring,jobjectArray,jobjectArray)
REFUSED(waitpid,kECHILD,jint,jint,jobject,jint)
REFUSED(prctl,kEINVAL,jint,jint,jlong,jlong,jlong,jlong)
REFUSED(link,kEACCES,void,jstring,jstring)
REFUSED(symlink,kEACCES,void,jstring,jstring)
REFUSED(mkfifo,kEACCES,void,jstring,jint)
REFUSED(removexattr,kENODATA,void,jstring,jstring)
REFUSED(mincore,kENOSYS,void,jlong,jlong,jbyteArray)
REFUSED(splice,kEINVAL,jlong,jobject,jobject,jobject,jobject,jlong,jint)
REFUSED(tcdrain,kENOTTY,void,jobject)
REFUSED(tcsendbreak,kENOTTY,void,jobject,jint)
REFUSED(getsockoptByte,kENOPROTOOPT,jint,jobject,jint,jint)
REFUSED(getsockoptInAddr,kENOPROTOOPT,jobject,jobject,jint,jint)
REFUSED(getsockoptUcred,kENOPROTOOPT,jobject,jobject,jint,jint)
REFUSED(setsockoptByte,kENOPROTOOPT,void,jobject,jint,jint,jint)
REFUSED(setsockoptIfreq,kENOPROTOOPT,void,jobject,jint,jint,jstring)
REFUSED(setsockoptIpMreqn,kENOPROTOOPT,void,jobject,jint,jint,jint)
REFUSED(setsockoptGroupReq,kENOPROTOOPT,void,jobject,jint,jint,jobject)
REFUSED(recvmsg,kENOTSUP,jint,jobject,jobject,jint)
REFUSED(sendmsg,kENOTSUP,jint,jobject,jobject,jint)
REFUSED(ioctlInetAddress,kENOTTY,jobject,jobject,jint,jstring)
ACCEPTED(madvise,jlong,jlong,jint)
ACCEPTED(munlock,jlong,jlong)
ACCEPTED(mlock,jlong,jlong)
JNINativeMethod methods[]={
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetegid","()I",identity),MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGeteuid","()I",identity),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetgid","()I",identity),MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetppid","()I",parent),
    NATIVE_METHOD(Linux,getpgid,"(I)I"),NATIVE_METHOD(Linux,getpwnam,"(" TEXT_ ")Landroid/system/StructPasswd;"),NATIVE_METHOD(Linux,umaskImpl,"(I)I"),
    NATIVE_METHOD(Linux,getrlimit,"(I)Landroid/system/StructRlimit;"),NATIVE_METHOD(Linux,kill,"(II)V"),NATIVE_METHOD(Linux,environ,"()[" TEXT_),
    NATIVE_METHOD(Linux,strsignal,"(I)" TEXT_),NATIVE_METHOD(Linux,realpath,"(" TEXT_ ")" TEXT_),NATIVE_METHOD(Linux,readlink,"(" TEXT_ ")" TEXT_),
    NATIVE_METHOD(Linux,fstatvfs,"(" FD ")Landroid/system/StructStatVfs;"),NATIVE_METHOD(Linux,fchmod,"(" FD "I)V"),NATIVE_METHOD(Linux,fchown,"(" FD "II)V"),
    NATIVE_METHOD(Linux,lchown,"(" TEXT_ "II)V"),NATIVE_METHOD(Linux,posix_fallocate,"(" FD "JJ)V"),NATIVE_METHOD(Linux,listxattr,"(" TEXT_ ")[" TEXT_),
    NATIVE_METHOD(Linux,isatty,"(" FD ")Z"),NATIVE_METHOD(Linux,dup,"(" FD ")" FD),NATIVE_METHOD(Linux,pipe2,"(I)[" FD),
    NATIVE_METHOD(Linux,readv,"(" FD "[Ljava/lang/Object;[I[I)I"),NATIVE_METHOD(Linux,writev,"(" FD "[Ljava/lang/Object;[I[I)I"),
    NATIVE_METHOD(Linux,sendfile,"(" FD FD "Landroid/system/Int64Ref;J)J"),NATIVE_METHOD(Linux,msync,"(JJI)V"),
    NATIVE_METHOD(Linux,getifaddrs,"()[Landroid/system/StructIfaddrs;"),NATIVE_METHOD(Linux,if_indextoname,"(I)" TEXT_),
    NATIVE_METHOD(Linux,if_nametoindex,"(" TEXT_ ")I"),NATIVE_METHOD(Linux,ioctlFlags,"(" FD TEXT_ ")I"),NATIVE_METHOD(Linux,ioctlMTU,"(" FD TEXT_ ")I"),
    MAKE_JNI_NATIVE_METHOD("madvise","(JJI)V",accepted_madvise),MAKE_JNI_NATIVE_METHOD("mlock","(JJ)V",accepted_mlock),
    MAKE_JNI_NATIVE_METHOD("munlock","(JJ)V",accepted_munlock),
    // An app may not change who it is, nor start programs of the PC.
    MAKE_JNI_NATIVE_METHOD("setegid","(I)V",refused_setegid),MAKE_JNI_NATIVE_METHOD("seteuid","(I)V",refused_seteuid),MAKE_JNI_NATIVE_METHOD("setgid","(I)V",refused_setgid),
    MAKE_JNI_NATIVE_METHOD("setuid","(I)V",refused_setuid),MAKE_JNI_NATIVE_METHOD("setpgid","(II)V",refused_setpgid),MAKE_JNI_NATIVE_METHOD("setregid","(II)V",refused_setregid),
    MAKE_JNI_NATIVE_METHOD("setreuid","(II)V",refused_setreuid),MAKE_JNI_NATIVE_METHOD("setsid","()I",refused_setsid),
    MAKE_JNI_NATIVE_METHOD("capget","(Landroid/system/StructCapUserHeader;)[Landroid/system/StructCapUserData;",refused_capget),
    MAKE_JNI_NATIVE_METHOD("capset","(Landroid/system/StructCapUserHeader;[Landroid/system/StructCapUserData;)V",refused_capset),
    MAKE_JNI_NATIVE_METHOD("execv","(" TEXT_ "[" TEXT_ ")V",refused_execv),MAKE_JNI_NATIVE_METHOD("execve","(" TEXT_ "[" TEXT_ "[" TEXT_ ")V",refused_execve),
    MAKE_JNI_NATIVE_METHOD("waitpid","(ILandroid/system/Int32Ref;I)I",refused_waitpid),MAKE_JNI_NATIVE_METHOD("prctl","(IJJJJ)I",refused_prctl),
    // Links and pipes with names: refused to apps on a phone too (link, mkfifo), or not kept by the guest file system.
    MAKE_JNI_NATIVE_METHOD("link","(" TEXT_ TEXT_ ")V",refused_link),MAKE_JNI_NATIVE_METHOD("symlink","(" TEXT_ TEXT_ ")V",refused_symlink),
    MAKE_JNI_NATIVE_METHOD("mkfifo","(" TEXT_ "I)V",refused_mkfifo),MAKE_JNI_NATIVE_METHOD("removexattr","(" TEXT_ TEXT_ ")V",refused_removexattr),
    MAKE_JNI_NATIVE_METHOD("mincore","(JJ[B)V",refused_mincore),
    MAKE_JNI_NATIVE_METHOD("splice","(" FD "Landroid/system/Int64Ref;" FD "Landroid/system/Int64Ref;JI)J",refused_splice),
    MAKE_JNI_NATIVE_METHOD("tcdrain","(" FD ")V",refused_tcdrain),MAKE_JNI_NATIVE_METHOD("tcsendbreak","(" FD "I)V",refused_tcsendbreak),
    // Socket options and messages the socket layer does not carry.
    MAKE_JNI_NATIVE_METHOD("getsockoptByte","(" FD "II)I",refused_getsockoptByte),MAKE_JNI_NATIVE_METHOD("getsockoptInAddr","(" FD "II)Ljava/net/InetAddress;",refused_getsockoptInAddr),
    MAKE_JNI_NATIVE_METHOD("getsockoptUcred","(" FD "II)Landroid/system/StructUcred;",refused_getsockoptUcred),
    MAKE_JNI_NATIVE_METHOD("setsockoptByte","(" FD "III)V",refused_setsockoptByte),MAKE_JNI_NATIVE_METHOD("setsockoptIfreq","(" FD "II" TEXT_ ")V",refused_setsockoptIfreq),
    MAKE_JNI_NATIVE_METHOD("setsockoptIpMreqn","(" FD "III)V",refused_setsockoptIpMreqn),
    MAKE_JNI_NATIVE_METHOD("setsockoptGroupReq","(" FD "IILandroid/system/StructGroupReq;)V",refused_setsockoptGroupReq),
    MAKE_JNI_NATIVE_METHOD("recvmsg","(" FD "Landroid/system/StructMsghdr;I)I",refused_recvmsg),MAKE_JNI_NATIVE_METHOD("sendmsg","(" FD "Landroid/system/StructMsghdr;I)I",refused_sendmsg),
    MAKE_JNI_NATIVE_METHOD("ioctlInetAddress","(" FD "I" TEXT_ ")Ljava/net/InetAddress;",refused_ioctlInetAddress),
};
}
void AndroDosRegisterMoreLinux(JNIEnv* env) {jniRegisterNativeMethods(env,"libcore/io/Linux",methods,NELEM(methods));}
