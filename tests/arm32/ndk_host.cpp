// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// A stand-in for AndroDosFrameworkResources.dll, for elf-libc-probe's mode "ndk" (tests/arm32/ndkfixture.c):
// graphics, sound, windows and assets that only write down what they are given, with every object and
// all memory above 4 GB. What a 32-bit library's calls become on the way is what is checked.
#include <windows.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include <deque>
#include <mutex>
#include "../../art/framework/windows/ndk_assets.h"
#include "../../art/framework/windows/ndk_windows.h"
#define SYSV __attribute__((sysv_abi))
#define EXPORTED extern "C" __declspec(dllexport)
namespace {
char seen[8192];size_t used=0;std::mutex seen_lock;
void say(const char* format,...){std::lock_guard<std::mutex> g(seen_lock);va_list a;va_start(a,format);used+=static_cast<size_t>(std::vsnprintf(seen+used,sizeof seen-used,format,a));va_end(a);}
uint8_t* high(size_t offset) {
    static auto* memory=static_cast<uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(0x600000000),1u<<20,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));return memory+offset;
}
template <class T> T* object(size_t n){return reinterpret_cast<T*>(high(0x1000*n));}
template <class F> void* sysv(F* f){return reinterpret_cast<void*>(f);}

// ---- EGL and OpenGL ES
SYSV void* get_display(void* native){return native?nullptr:object<void>(1);}
SYSV uint32_t initialize(void* d,int32_t* major,int32_t* minor){*major=1;*minor=5;return d==object<void>(1);}
SYSV uint32_t choose(void* d,const int32_t* want,void** configs,int32_t size,int32_t* count) {
    if(d!=object<void>(1) || want[0]!=0x3024 || want[1]!=8 || want[2]!=0x3038)return 0;
    for(int i=0;configs && i<3 && i<size;++i)configs[i]=high(0x2000+static_cast<size_t>(i)*64);
    *count=3;return 1;
}
SYSV uint32_t config_attribute(void*,void* config,int32_t name,int32_t* value){*value=static_cast<int32_t>((static_cast<uint8_t*>(config)-high(0x2000))/64)+100;return name==0x3028;}
SYSV const char* query_string(void*,int32_t){std::strcpy(reinterpret_cast<char*>(high(0x3000)),"stand-in");return reinterpret_cast<char*>(high(0x3000));}
SYSV void* create_image(void*,void* context,uint32_t target,void* buffer,const intptr_t* a){say("image %d %x %d %llx %llx %llx %lld %llx\n",context==nullptr,target,static_cast<int>(reinterpret_cast<uintptr_t>(buffer)),(long long)a[0],(long long)a[1],(long long)a[2],(long long)a[3],(long long)a[4]);return object<void>(4);}
SYSV void shader_source(uint32_t shader,int32_t n,const char* const* text,const int32_t* lengths){std::string all;for(int i=0;i<n;++i)all+=lengths && lengths[i]>=0?std::string(text[i],static_cast<size_t>(lengths[i])):std::string(text[i]);say("source %u %s\n",shader,all.c_str());}
SYSV void uniform_matrix(int32_t at,int32_t n,uint8_t transpose,const float* v){say("matrix %d %d %d %g %g\n",at,n,transpose,v[0],v[15]);}
SYSV void clear_color(float r,float g,float b,float a){say("clear %g %g %g %g\n",r,g,b,a);}
SYSV void depth_range(float a,float b){say("depth %g %g\n",a,b);}
SYSV void sub_image(uint32_t t,int32_t l,int32_t x,int32_t y,int32_t z,int32_t w,int32_t h,int32_t d,uint32_t f,uint32_t type,const void* p){say("sub %x %d %d %d %d %d %d %d %x %x %g\n",t,l,x,y,z,w,h,d,f,type,*static_cast<const float*>(p));}
const void* attribute=nullptr;
SYSV void attrib_pointer(uint32_t,int32_t,uint32_t,uint8_t,int32_t,const void* p){attribute=p;}
SYSV void get_attrib_pointer(uint32_t,uint32_t,void** p){*p=const_cast<void*>(attribute);}
char* buffer(){static char* p=[]{auto* b=reinterpret_cast<char*>(high(0x5000));std::memcpy(b,"0123456789abcdef",16);return b;}();return p;}
void* mapped=nullptr;
SYSV void* map_range(uint32_t,int64_t offset,int64_t length,uint32_t access){say("map %lld %lld %x\n",(long long)offset,(long long)length,access);if(offset+length>16)return nullptr;return mapped=buffer()+offset;}
SYSV void flush_range(uint32_t,int64_t offset,int64_t length){say("flush %lld %lld [%.16s]\n",(long long)offset,(long long)length,buffer());}
SYSV uint8_t unmap(uint32_t){const bool was=mapped;mapped=nullptr;say("unmap [%.16s]\n",buffer());return was;}
SYSV void buffer_pointer(uint32_t,uint32_t,void** p){*p=mapped;}
SYSV const uint8_t* get_string(uint32_t){return reinterpret_cast<const uint8_t*>(std::strcpy(reinterpret_cast<char*>(high(0x3100)),"OpenGL ES 3.2 stand-in"));}
using Debug=void (SYSV*)(uint32_t,uint32_t,uint32_t,uint32_t,int32_t,const char*,const void*);
SYSV void debug_callback(Debug f,const void* user){std::strcpy(reinterpret_cast<char*>(high(0x3200)),"a message");f(0x8246,0x824c,77,0x9146,9,reinterpret_cast<char*>(high(0x3200)),user);}
SYSV void* proc(const char* name);
struct Name {const char* name;void* f;};
const Name kGl[]={{"eglGetDisplay",sysv(&get_display)},{"eglInitialize",sysv(&initialize)},{"eglChooseConfig",sysv(&choose)},{"eglGetConfigAttrib",sysv(&config_attribute)},{"eglQueryString",sysv(&query_string)},
    {"eglCreateImage",sysv(&create_image)},{"eglGetProcAddress",sysv(&proc)},{"glShaderSource",sysv(&shader_source)},{"glUniformMatrix4fv",sysv(&uniform_matrix)},{"glClearColor",sysv(&clear_color)},{"glDepthRangef",sysv(&depth_range)},
    {"glTexSubImage3D",sysv(&sub_image)},{"glVertexAttribPointer",sysv(&attrib_pointer)},{"glGetVertexAttribPointerv",sysv(&get_attrib_pointer)},{"glMapBufferRange",sysv(&map_range)},{"glFlushMappedBufferRange",sysv(&flush_range)},
    {"glUnmapBuffer",sysv(&unmap)},{"glGetBufferPointerv",sysv(&buffer_pointer)},{"glGetString",sysv(&get_string)},{"glDebugMessageCallbackKHR",sysv(&debug_callback)}};
SYSV void* proc(const char* name){for(const auto& g:kGl)if(!std::strcmp(g.name,name))return g.f;return nullptr;}

// ---- OpenSL ES: an engine, a mix and a player whose thread "plays" at once
struct Iid {uint32_t a;uint16_t b,c,d;uint8_t e[6];};
struct Itf {void* const* methods;};
using Callback=void (SYSV*)(void*,void*);
Itf* itf(int n){return reinterpret_cast<Itf*>(high(0x8000+static_cast<size_t>(n)*sizeof(Itf)));}
enum {kEngineObject,kEngine,kMix,kPlayer,kPlay,kQueue,kVolume,kConfiguration,kCount};
const char* const kIid[]={"SL_IID_OBJECT","SL_IID_ENGINE","SL_IID_PLAY","SL_IID_RECORD","SL_IID_VOLUME","SL_IID_BUFFERQUEUE","SL_IID_ANDROIDSIMPLEBUFFERQUEUE","SL_IID_ANDROIDCONFIGURATION","SL_IID_SEEK"};
Iid* iid(int n){auto* v=reinterpret_cast<Iid*>(high(0x9000))+n;*v={static_cast<uint32_t>(n)+1,2,3,4,{5}};return v;}
int number(const void* id){for(int n=0;n<9;++n)if(!std::memcmp(iid(n),id,16))return n;return -1;}
std::deque<std::pair<const void*,uint32_t>> queue;std::mutex queue_lock;Callback callback=nullptr;void* context=nullptr;bool playing=false;uint32_t done=0;std::thread worker;
SYSV uint32_t realize(Itf* self,uint32_t async){say("realize %d %u\n",static_cast<int>(self-itf(0)),async);return 0;}
SYSV uint32_t get_interface(Itf* self,const void* id,void** out) {
    const int n=number(id),of=static_cast<int>(self-itf(0));
    const int found=of==kEngineObject && n==1?kEngine:of==kPlayer && n==2?kPlay:of==kPlayer && n==6?kQueue:of==kPlayer && n==4?kVolume:of==kPlayer && n==7?kConfiguration:-1;
    if(found<0)return 12;
    *out=itf(found);return 0;
}
SYSV void destroy(Itf* self){say("destroy %d\n",static_cast<int>(self-itf(0)));if(self==itf(kPlayer) && worker.joinable())worker.join();}
SYSV uint32_t create_mix(Itf*,void** out,uint32_t n,const void* const*,const uint32_t*){*out=itf(kMix);return n;}
struct Two {const void* a;const void* b;};struct Output {uint32_t type;void* mix;};
SYSV uint32_t create_player(Itf* self,void** out,const Two* source,const Two* sink,uint32_t n,const void* const* ids,const uint32_t* required) {
    const auto* l=static_cast<const uint32_t*>(source->a);const auto* f=static_cast<const uint32_t*>(source->b);const auto* o=static_cast<const Output*>(sink->a);
    say("player %d %x %u pcm %u %u %u %u mix %u %d ids %d %d %d req %u %u\n",self==itf(kEngine),l[0],l[1],f[0],f[1],f[2],f[6],o->type,o->mix==itf(kMix),number(ids[0]),number(ids[1]),number(ids[2]),required[0],required[1]);
    *out=itf(kPlayer);return n==3?0:2;
}
SYSV uint32_t nothing(){return 12;}
SYSV uint32_t enqueue(Itf*,const void* data,uint32_t size){std::lock_guard<std::mutex> g(queue_lock);queue.push_back({data,size});return 0;}
SYSV uint32_t queue_state(Itf*,uint32_t* s){std::lock_guard<std::mutex> g(queue_lock);s[0]=static_cast<uint32_t>(queue.size());s[1]=done;return 0;}
SYSV uint32_t register_callback(Itf*,Callback f,void* c){callback=f;context=c;return 0;}
SYSV uint32_t play_state(Itf*,uint32_t state) {
    say("state %u\n",state);if(state!=3 || playing)return 0;
    playing=true;
    worker=std::thread([]{
        HMODULE vm=GetModuleHandleW(nullptr);auto enter=reinterpret_cast<void (*)()>(GetProcAddress(vm,"AndroDosAppElfEnterThread"));
        for(;;) {
            std::pair<const void*,uint32_t> b{};
            {std::lock_guard<std::mutex> g(queue_lock);if(queue.empty())return;b=queue.front();queue.pop_front();++done;}
            say("play %d %u\n",*static_cast<const short*>(b.first),b.second);if(enter)enter();callback(itf(kQueue),context);
        }
    });
    return 0;
}
SYSV uint32_t set_volume(Itf*,int16_t level){say("volume %d\n",level);return 0;}
SYSV uint32_t max_volume(Itf*,int16_t* level){*level=-3;return 0;}
SYSV uint32_t configure(Itf*,const char* key,const void* value,uint32_t size){say("configure %s %d %u\n",key,*static_cast<const int32_t*>(value),size);return 0;}
SYSV uint32_t create_engine(void** out,uint32_t options,const void*,uint32_t n,const void* const*,const uint32_t*) {
    static void* object[10],*engine[15],*play[12],*queue_methods[4],*volume[9],*configuration[4];
    for(void*& m:engine)m=sysv(&nothing);
    object[0]=sysv(&realize);object[3]=sysv(&get_interface);object[6]=sysv(&destroy);engine[2]=sysv(&create_player);engine[7]=sysv(&create_mix);play[0]=sysv(&play_state);
    queue_methods[0]=sysv(&enqueue);queue_methods[2]=sysv(&queue_state);queue_methods[3]=sysv(&register_callback);volume[0]=sysv(&set_volume);volume[2]=sysv(&max_volume);configuration[0]=sysv(&configure);
    void* const* tables[kCount]={object,engine,object,object,play,queue_methods,volume,configuration};for(int i=0;i<kCount;++i)itf(i)->methods=tables[i];
    *out=itf(kEngineObject);return options|n;
}

// ---- windows and assets
struct Buffer {int32_t width,height,stride,format;void* bits;uint32_t reserved[6];};struct Rect {int32_t left,top,right,bottom;};
uint32_t* pixels(){return reinterpret_cast<uint32_t*>(high(0xa000));}
int32_t window_lock(ANativeWindow* w,ANativeWindow_Buffer* out,ARect* dirty) {
    auto* d=reinterpret_cast<Rect*>(dirty);say("lock %d %d %d %d %d\n",reinterpret_cast<void*>(w)==object<void>(12),d->left,d->top,d->right,d->bottom);d->right=10;pixels()[17]=0xabcdef;
    *reinterpret_cast<Buffer*>(out)={10,4,16,1,pixels(),{}};return 0;
}
int32_t window_post(ANativeWindow*){say("post %x %x %x\n",pixels()[17],pixels()[55],pixels()[0]);return 0;}
const char kAsset[]="what an asset holds";
}  // namespace
EXPORTED int AndroDosAppGlAvailable(){return 1;}
EXPORTED void* AndroDosAppGlSysvSymbol(const char* name){return proc(name);}
EXPORTED void* AndroDosOpenSlesSymbol(const char* name) {
    if(!std::strcmp(name,"slCreateEngine"))return sysv(&create_engine);
    for(int n=0;n<9;++n)if(!std::strcmp(name,kIid[n])){auto* variable=reinterpret_cast<void**>(high(0x9800))+n;*variable=iid(n);return variable;}
    return nullptr;
}
EXPORTED const AndroDosNdkWindows* AndroDosNdkWindowFunctions() {
    static AndroDosNdkWindows w{};w.size=sizeof w;w.width=[](ANativeWindow*){return 10;};w.height=[](ANativeWindow*){return 4;};w.lock=&window_lock;w.unlock_and_post=&window_post;return &w;
}
EXPORTED const AndroDosNdkAssets* AndroDosNdkAssetFunctions() {
    static AndroDosNdkAssets a{};a.size=sizeof a;a.buffer=[](void*)->const void*{std::memcpy(high(0xb000),kAsset,sizeof kAsset-1);return high(0xb000);};
    a.length64=[](void*)->int64_t{return sizeof kAsset-1;};a.close=[](void* p){say("close %d\n",p==object<void>(13));};return &a;
}
EXPORTED void* stand_in(int n){return object<void>(static_cast<size_t>(n));}
EXPORTED const char* stand_in_text(){return seen;}
