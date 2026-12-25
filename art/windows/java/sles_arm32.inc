// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Part of app_native.cpp: OpenSL ES for 32-bit ARM libraries. An interface is a pointer to a table of
// methods, so the library gets a small one of its own for each, with a table of guest addresses. The
// methods' signatures are the headers' (arm32_sles.inc), but for the ones in own_method below. Which
// interface it is, is known where it is handed out: GetInterface, and the functions that make objects.
namespace sles32 {
using ndk32::word;using ndk32::wide;using jni32::low;
constexpr uint32_t kInvalidParameter=2,kMemoryFailure=3,kUnsupported=12;
struct Methods {const char* name;const char* signatures[16];};
constexpr Methods kMethods[]={
#include "arm32_sles.inc"
};
const void* host_iid(const char* name){const auto* variable=static_cast<void* const*>(opensles_import(name));return variable?*variable:nullptr;}
const Methods* interface_named(const void* iid) {
    for(const auto& m:kMethods)if(const void* host=host_iid(m.name))if(iid && !std::memcmp(host,iid,16))return &m;
    return nullptr;
}

// ---- interfaces
struct Interface {uint32_t methods,padding;void* host;};
std::mutex interfaces_lock;std::unordered_map<void*,uint32_t>& interfaces=*new std::unordered_map<void*,uint32_t>;
void* host_interface(uint32_t guest){return guest?low<const Interface>(guest)->host:nullptr;}
uint32_t guest_interface(void* host) {
    if(!host)return 0;
    std::lock_guard<std::mutex> guard(interfaces_lock);const auto it=interfaces.find(host);
    if(it!=interfaces.end())return it->second;
    adr_bionic::log_line("ANDRODOS_ARM an OpenSL ES interface that was never handed out");return 0;
}
void* const* methods_of(void* host){return *static_cast<void* const* const*>(host);}
template <class F> F method(uint32_t self,int n){return reinterpret_cast<F>(methods_of(host_interface(self))[n]);}
uint32_t table_of(void* const* host,const Methods& m);
uint32_t give_interface(void* host,const char* name) {
    if(!host)return 0;
    const Methods* m=nullptr;for(const auto& known:kMethods)if(!std::strcmp(known.name,name))m=&known;
    if(!m)return 0;
    const uint32_t table=table_of(methods_of(host),*m);
    std::lock_guard<std::mutex> guard(interfaces_lock);auto& slot=interfaces[host];
    if(slot && low<Interface>(slot)->methods==table)return slot;
    static Interface* block=nullptr;static size_t left=0;
    if(!left){block=static_cast<Interface*>(adr_arm32::low_reserve(65536,MEM_COMMIT,PAGE_READWRITE));if(!block)adr_bionic::fatal("ANDRODOS_ARM no memory below 4 GB for OpenSL ES");left=65536/sizeof(Interface);}
    *block={table,0,host};slot=word(block);++block;--left;return slot;
}

// ---- the variables SL_IID_*, and what they point at
uint32_t iid_variable(const char* name) {
    static std::mutex lock;static auto& known=*new std::unordered_map<std::string,uint32_t>;static uint8_t* block=nullptr;static size_t used=0;
    std::lock_guard<std::mutex> guard(lock);auto& slot=known[name];
    if(!slot) {
        if(!block)block=static_cast<uint8_t*>(adr_arm32::low_reserve(65536,MEM_COMMIT,PAGE_READWRITE));
        const void* host=host_iid(name);if(!block || !host || used+32>65536)return 0;
        uint8_t* at=block+used;used+=32;std::memcpy(at+16,host,16);*reinterpret_cast<uint32_t*>(at)=word(at+16);slot=word(at);
    }
    return slot;
}
uint32_t guest_iid(const void* host){const Methods* m=interface_named(host);return m?*low<uint32_t>(iid_variable(m->name)):0;}

// ---- sources and sinks: a locator and a format, some of which hold pointers
struct Source {const void* locator;const void* format;};
struct Source32 {uint32_t locator,format;};
class Data {
public:
    explicit Data(const Source32* user) {
        if(!user)return;
        const auto* l=low<const uint32_t>(user->locator);const auto* f=low<const uint32_t>(user->format);source={l,f};value=&source;
        if(l && l[0]==4){locator.output={4,host_interface(l[1])};source.locator=&locator;}               // SL_DATALOCATOR_OUTPUTMIX
        else if(l && l[0]==3){locator.device={3,l[1],l[2],host_interface(l[3])};source.locator=&locator;}  // SL_DATALOCATOR_IODEVICE
        else if(l && l[0]==1){locator.uri={1,low(l[1])};source.locator=&locator;}                          // SL_DATALOCATOR_URI
        else if(l && l[0]==2){locator.memory={2,low(l[1]),l[2]};source.locator=&locator;}                  // SL_DATALOCATOR_ADDRESS
        if(f && f[0]==1){mime={1,low(f[1]),f[2]};source.format=&mime;}                                     // SL_DATAFORMAT_MIME
    }
    Data(const Data&)=delete;
    const Source* value=nullptr;
private:
    struct Pointer {uint32_t type;void* p;};struct Device {uint32_t type,kind,id;void* device;};struct Memory {uint32_t type;void* p;uint32_t length;};
    union {Pointer output,uri;Device device;Memory memory;} locator{};Memory mime{};Source source{};
};

// ---- the methods of their own
SYSV uint32_t object_interface(uint32_t self,const void* iid,uint32_t* out) {
    if(!out)return kInvalidParameter;
    const Methods* m=interface_named(iid);void* host=nullptr;
    const uint32_t r=method<uint32_t (SYSV*)(void*,const void*,void**)>(self,3)(host_interface(self),iid,&host);
    *out=0;if(r)return r;
    if(!m){adr_bionic::log_line("ANDRODOS_ARM an OpenSL ES interface that is not known to 32-bit code yet");return kUnsupported;}
    *out=give_interface(host,m->name);return r;
}
SYSV uint32_t object_loss_of_control(uint32_t self,int16_t count,const uint32_t* ids,uint32_t enabled) {
    return method<uint32_t (SYSV*)(void*,int16_t,const void* const*,uint32_t)>(self,9)(host_interface(self),count,wide<const void>(ids,count>0?static_cast<size_t>(count):0).data(),enabled);
}
template <int Method> SYSV uint32_t engine_player(uint32_t self,uint32_t* out,const Source32* source,const Source32* sink,uint32_t count,const uint32_t* ids,const uint32_t* required) {
    const Data from(source),to(sink);void* host=nullptr;
    const uint32_t r=method<uint32_t (SYSV*)(void*,void**,const Source*,const Source*,uint32_t,const void* const*,const uint32_t*)>(self,Method)(
        host_interface(self),out?&host:nullptr,from.value,to.value,count,ids?wide<const void>(ids,count).data():nullptr,required);
    if(out)*out=r?0:give_interface(host,"SL_IID_OBJECT");
    return r;
}
SYSV uint32_t engine_output_mix(uint32_t self,uint32_t* out,uint32_t count,const uint32_t* ids,const uint32_t* required) {
    void* host=nullptr;
    const uint32_t r=method<uint32_t (SYSV*)(void*,void**,uint32_t,const void* const*,const uint32_t*)>(self,7)(host_interface(self),out?&host:nullptr,count,ids?wide<const void>(ids,count).data():nullptr,required);
    if(out)*out=r?0:give_interface(host,"SL_IID_OBJECT");
    return r;
}
SYSV uint32_t engine_nothing(){return kUnsupported;}
SYSV uint32_t engine_supported(uint32_t self,uint32_t object,uint32_t index,uint32_t* out) {
    const void* iid=nullptr;const uint32_t r=method<uint32_t (SYSV*)(void*,uint32_t,uint32_t,const void**)>(self,11)(host_interface(self),object,index,out?&iid:nullptr);
    if(out && !r)*out=guest_iid(iid);
    return r;
}
void configuration_java(adr_arm32::State& s,uint64_t host) {
    adr_arm32::Arguments in(s);const uint32_t self=in.word(),type=in.word();auto* out=in.pointer<uint32_t>();jobject proxy=nullptr;
    const uint32_t r=reinterpret_cast<uint32_t (SYSV*)(void*,uint32_t,jobject*)>(host)(host_interface(self),type,out?&proxy:nullptr);
    if(out)*out=r?0:jni32::local_token(proxy);
    adr_arm32::set_result(s,r);
}
uint32_t own_method(const char* name,int n,void* host) {
    struct Own {const char* name;int n;const void* function;const char* signature;};
    static const Own own[]={
        {"SL_IID_OBJECT",3,reinterpret_cast<const void*>(&object_interface),"iupp"},{"SL_IID_OBJECT",9,reinterpret_cast<const void*>(&object_loss_of_control),"iuspi"},
        {"SL_IID_ENGINE",2,reinterpret_cast<const void*>(&engine_player<2>),"iupppipp"},{"SL_IID_ENGINE",3,reinterpret_cast<const void*>(&engine_player<3>),"iupppipp"},
        {"SL_IID_ENGINE",7,reinterpret_cast<const void*>(&engine_output_mix),"iupipp"},{"SL_IID_ENGINE",11,reinterpret_cast<const void*>(&engine_supported),"iuiip"},
    };
    for(const auto& o:own)if(!std::strcmp(o.name,name) && o.n==n)return adr_arm32::host_function(o.function,o.signature);
    if(!std::strcmp(name,"SL_IID_ANDROIDCONFIGURATION") && n==2)return adr_arm32::guest_function(&configuration_java,reinterpret_cast<uint64_t>(host));
    return 0;
}
uint32_t table_of(void* const* host,const Methods& m) {
    static std::mutex lock;static auto& known=*new std::map<std::pair<const void*,const void*>,uint32_t>;static uint32_t* block=nullptr;static size_t used=0;
    std::lock_guard<std::mutex> guard(lock);auto& slot=known[{host,&m}];
    if(!slot) {
        if(!block)block=static_cast<uint32_t*>(adr_arm32::low_reserve(65536,MEM_COMMIT,PAGE_READWRITE));
        if(!block || used+16>65536/4)adr_bionic::fatal("ANDRODOS_ARM no memory below 4 GB for OpenSL ES");
        uint32_t* table=block+used;used+=16;
        for(int n=0;n<16 && m.signatures[n];++n)if(host[n]) {
            table[n]=own_method(m.name,n,host[n]);
            if(!table[n])table[n]=m.signatures[n][0]?adr_arm32::host_function(host[n],m.signatures[n]):adr_arm32::host_function(reinterpret_cast<const void*>(&engine_nothing),"i");
        }
        slot=word(table);
    }
    return slot;
}

// ---- libOpenSLES.so's own functions
SYSV uint32_t create_engine(uint32_t* out,uint32_t options,const void* list,uint32_t count,const uint32_t* ids,const uint32_t* required) {
    static const auto real=reinterpret_cast<uint32_t (SYSV*)(void**,uint32_t,const void*,uint32_t,const void* const*,const uint32_t*)>(opensles_import("slCreateEngine"));
    void* host=nullptr;const uint32_t r=real(out?&host:nullptr,options,list,count,ids?wide<const void>(ids,count).data():nullptr,required);
    if(out)*out=r?0:give_interface(host,"SL_IID_OBJECT");
    return r;
}
SYSV uint32_t engine_interface(uint32_t index,uint32_t* out) {
    static const auto real=reinterpret_cast<uint32_t (SYSV*)(uint32_t,const void**)>(opensles_import("slQuerySupportedEngineInterfaces"));
    const void* iid=nullptr;const uint32_t r=real(index,out?&iid:nullptr);if(out && !r)*out=guest_iid(iid);
    return r;
}
void* for_library(const char* name,void* host) {
    uint32_t address=0;
    if(!std::strncmp(name,"SL_IID_",7))address=iid_variable(name);
    else if(!std::strcmp(name,"slCreateEngine"))address=adr_arm32::host_function(reinterpret_cast<const void*>(&create_engine),"ipipipp");
    else if(!std::strcmp(name,"slQuerySupportedEngineInterfaces"))address=adr_arm32::host_function(reinterpret_cast<const void*>(&engine_interface),"iip");
    else if(!std::strcmp(name,"slQueryNumSupportedEngineInterfaces"))address=adr_arm32::host_function(host,"ip");
    return low(address);
}
}  // namespace sles32
