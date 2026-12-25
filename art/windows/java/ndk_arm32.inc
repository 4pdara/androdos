// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Part of app_native.cpp: the NDK's functions for 32-bit ARM libraries (guest_arm32.hpp).
//
// A function that is found for a library gets a guest address by its signature, which
// scripts/arm32-signatures.py reads from the NDK's headers. The ones below cannot be said by a
// signature: structures and lists that hold pointers have another layout, and memory that the host
// hands out (pixels, mapped buffers, an asset) lies above 4 GB. For that memory the library gets a copy
// in its own heap, which is written back where Android would have written the memory itself.
namespace ndk32 {
using jni32::low;using jni32::fits;using jni32::allocate;using jni32::release;
uint32_t word(const void* p){return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p));}

// The host's function under a name, as the library's search found it.
std::mutex hosts_lock;std::unordered_map<std::string,void*>& hosts=*new std::unordered_map<std::string,void*>;
void* host_of(const char* name) {
    {std::lock_guard<std::mutex> guard(hosts_lock);const auto it=hosts.find(name);if(it!=hosts.end())return it->second;}
    if(void* p=gl_import(name))return p;
    return android_import(name);
}
#define ADR_HOST(name,type) static const auto real=reinterpret_cast<type>(host_of(name))

// ---- lists of pointers
template <class T> std::vector<T*> wide(const uint32_t* list,size_t count) {
    std::vector<T*> out(count);for(size_t i=0;list && i<count;++i)out[i]=low<T>(list[i]);return out;
}
std::vector<void*> objects(const uint32_t* list,size_t count) {
    std::vector<void*> out(count);for(size_t i=0;list && i<count;++i)out[i]=adr_arm32::object_of(list[i]);return out;
}

// ---- copies of the host's memory
struct Shadow {void* host;uint32_t memory;size_t bytes;bool write;int users;};
std::mutex shadows_lock;
// No further than the host's memory goes.
size_t readable(const void* p,size_t bytes) {
    size_t seen=0;
    while(seen<bytes) {
        MEMORY_BASIC_INFORMATION m{};const auto* at=static_cast<const char*>(p)+seen;
        if(!VirtualQuery(at,&m,sizeof m) || m.State!=MEM_COMMIT || (m.Protect&(PAGE_NOACCESS|PAGE_GUARD)))break;
        seen+=static_cast<size_t>(static_cast<const char*>(m.BaseAddress)+m.RegionSize-at);
    }
    return std::min(seen,bytes);
}
bool shadow(Shadow& s,void* host,size_t bytes,bool read,bool write) {
    if(read || write)bytes=readable(host,bytes);
    s={host,allocate(bytes),bytes,write,1};if(!s.memory){adr_bionic::log_line("ANDRODOS_ARM no memory below 4 GB for a copy of %llu bytes",static_cast<unsigned long long>(bytes));return false;}
    if(read)std::memcpy(low(s.memory),host,bytes);
    return true;
}
void give_back(const Shadow& s){if(s.write)std::memcpy(s.host,low(s.memory),s.bytes);release(s.memory);}

// ---- windows
struct WindowBuffer {int32_t width,height,stride,format;void* bits;uint32_t reserved[6];};
struct WindowBuffer32 {int32_t width,height,stride,format;uint32_t bits,reserved[6];};
size_t pixel_size(int32_t format) {
    switch(format) {
    case 1:case 2:case 5:case 0x2b:case 0x31:case 0x32:case 0x33:return 4;case 3:return 3;case 4:case 0x30:return 2;case 0x16:case 0x34:return 8;
    case 0x21:case 0x35:case 0x38:return 1;default:return 4;
    }
}
std::unordered_map<void*,Shadow>& window_shadows=*new std::unordered_map<void*,Shadow>;
SYSV int32_t window_lock(void* window,WindowBuffer32* out,void* dirty) {
    ADR_HOST("ANativeWindow_lock",int32_t (SYSV*)(void*,WindowBuffer*,void*));
    WindowBuffer b{};const int32_t r=real(window,&b,dirty);
    if(r || !out)return r;
    std::memcpy(out,&b,16);std::memcpy(out->reserved,b.reserved,sizeof b.reserved);
    if(fits(b.bits)){out->bits=word(b.bits);return r;}
    Shadow s;
    if(!shadow(s,b.bits,static_cast<size_t>(b.stride)*static_cast<size_t>(b.height)*pixel_size(b.format),true,true)) {
        reinterpret_cast<int32_t (SYSV*)(void*)>(host_of("ANativeWindow_unlockAndPost"))(window);return -12;
    }
    {std::lock_guard<std::mutex> guard(shadows_lock);window_shadows[window]=s;}
    out->bits=s.memory;return r;
}
SYSV int32_t window_post(void* window) {
    ADR_HOST("ANativeWindow_unlockAndPost",int32_t (SYSV*)(void*));Shadow s{};
    {std::lock_guard<std::mutex> guard(shadows_lock);const auto it=window_shadows.find(window);if(it!=window_shadows.end()){s=it->second;window_shadows.erase(it);}}
    if(s.memory)give_back(s);
    return real(window);
}

// ---- bitmaps: locks of one bitmap may nest, and all get the same memory
std::unordered_map<void*,Shadow>& bitmap_shadows=*new std::unordered_map<void*,Shadow>;
struct BitmapInfo {uint32_t width,height,stride;int32_t format;uint32_t flags;};
SYSV int bitmap_lock32(JNIEnv* env,jobject bitmap,uint32_t* out) {
    ADR_HOST("AndroidBitmap_lockPixels",int (SYSV*)(JNIEnv*,jobject,void**));
    static const auto info=reinterpret_cast<int (SYSV*)(JNIEnv*,jobject,BitmapInfo*)>(host_of("AndroidBitmap_getInfo"));
    static const auto unlock=reinterpret_cast<int (SYSV*)(JNIEnv*,jobject)>(host_of("AndroidBitmap_unlockPixels"));
    BitmapInfo i{};void* pixels=nullptr;int r=info(env,bitmap,&i);if(!r)r=real(env,bitmap,&pixels);
    if(r)return r;
    if(fits(pixels)){if(out)*out=word(pixels);return 0;}
    std::lock_guard<std::mutex> guard(shadows_lock);auto it=bitmap_shadows.find(pixels);
    if(it!=bitmap_shadows.end())++it->second.users;
    else {
        Shadow s;if(!shadow(s,pixels,static_cast<size_t>(i.stride)*i.height,true,true)){unlock(env,bitmap);return -3;}  // ANDROID_BITMAP_RESULT_ALLOCATION_FAILED
        it=bitmap_shadows.emplace(pixels,s).first;
    }
    if(out)*out=it->second.memory;
    return 0;
}
SYSV int bitmap_unlock32(JNIEnv* env,jobject bitmap) {
    ADR_HOST("AndroidBitmap_unlockPixels",int (SYSV*)(JNIEnv*,jobject));
    static const auto lock=reinterpret_cast<int (SYSV*)(JNIEnv*,jobject,void**)>(host_of("AndroidBitmap_lockPixels"));
    void* pixels=nullptr;
    if(!lock(env,bitmap,&pixels)) {  // only to learn where they are
        Shadow s{};
        {
            std::lock_guard<std::mutex> guard(shadows_lock);const auto it=bitmap_shadows.find(pixels);
            if(it!=bitmap_shadows.end() && --it->second.users==0){s=it->second;bitmap_shadows.erase(it);}
        }
        if(s.memory)give_back(s);
        real(env,bitmap);
    }
    return real(env,bitmap);
}

// ---- assets: the memory lasts as long as the asset
std::unordered_map<void*,uint32_t>& asset_copies=*new std::unordered_map<void*,uint32_t>;
SYSV uint32_t asset_buffer(void* asset) {
    ADR_HOST("AAsset_getBuffer",const void* (SYSV*)(void*));
    static const auto length=reinterpret_cast<int64_t (SYSV*)(void*)>(host_of("AAsset_getLength64"));
    {std::lock_guard<std::mutex> guard(shadows_lock);const auto it=asset_copies.find(asset);if(it!=asset_copies.end())return it->second;}
    const void* host=real(asset);if(!host || fits(host))return word(host);
    Shadow s;if(!shadow(s,const_cast<void*>(host),static_cast<size_t>(length(asset)),true,false))return 0;
    std::lock_guard<std::mutex> guard(shadows_lock);asset_copies[asset]=s.memory;return s.memory;
}
SYSV void asset_close(void* asset) {
    ADR_HOST("AAsset_close",void (SYSV*)(void*));uint32_t copy=0;
    {std::lock_guard<std::mutex> guard(shadows_lock);const auto it=asset_copies.find(asset);if(it!=asset_copies.end()){copy=it->second;asset_copies.erase(it);}}
    real(asset);release(copy);
}

// ---- hardware buffers
struct BufferDescription {uint32_t width,height,layers,format;uint64_t usage;uint32_t stride,rfu0;uint64_t rfu1;};
struct Planes {uint32_t count;struct {void* data;uint32_t pixel_stride,row_stride;} planes[4];};
struct Planes32 {uint32_t count;struct {uint32_t data,pixel_stride,row_stride;} planes[4];};
std::unordered_map<void*,std::vector<Shadow>>& buffer_shadows=*new std::unordered_map<void*,std::vector<Shadow>>;
BufferDescription describe(void* buffer) {
    static const auto function=reinterpret_cast<void (SYSV*)(void*,BufferDescription*)>(host_of("AHardwareBuffer_describe"));
    BufferDescription d{};if(function)function(buffer,&d);
    return d;
}
constexpr uint64_t kCpuWrite=0xf0;
int buffer_copy(void* buffer,uint64_t usage,void* host,size_t bytes,uint32_t& memory) {
    if(fits(host)){memory=word(host);std::lock_guard<std::mutex> guard(shadows_lock);buffer_shadows[buffer].push_back({});return 0;}
    Shadow s;
    if(!shadow(s,host,bytes,true,(usage&kCpuWrite)!=0)){reinterpret_cast<int (SYSV*)(void*,int32_t*)>(host_of("AHardwareBuffer_unlock"))(buffer,nullptr);return -12;}
    memory=s.memory;std::lock_guard<std::mutex> guard(shadows_lock);buffer_shadows[buffer].push_back(s);return 0;
}
SYSV int buffer_lock_info32(void* buffer,uint64_t usage,int32_t fence,const void* rect,uint32_t* out,int32_t* pixel,int32_t* row) {
    static const auto real=reinterpret_cast<int (SYSV*)(void*,uint64_t,int32_t,const void*,void**)>(host_of("AHardwareBuffer_lock"));
    void* host=nullptr;const int r=real(buffer,usage,fence,rect,&host);if(r || !out)return r;
    const BufferDescription d=describe(buffer);const size_t size=pixel_size(static_cast<int32_t>(d.format));
    if(pixel)*pixel=static_cast<int32_t>(size);
    if(row)*row=static_cast<int32_t>(size*d.stride);
    return buffer_copy(buffer,usage,host,size*d.stride*d.height*std::max(d.layers,1u),*out);
}
SYSV int buffer_lock32(void* buffer,uint64_t usage,int32_t fence,const void* rect,uint32_t* out){return buffer_lock_info32(buffer,usage,fence,rect,out,nullptr,nullptr);}
SYSV int buffer_lock_planes32(void* buffer,uint64_t usage,int32_t fence,const void* rect,Planes32* out) {
    ADR_HOST("AHardwareBuffer_lockPlanes",int (SYSV*)(void*,uint64_t,int32_t,const void*,Planes*));
    Planes p{};const int r=real(buffer,usage,fence,rect,&p);if(r || !out)return r;
    // The planes are parts of one piece of memory, and may lie inside each other.
    const BufferDescription d=describe(buffer);uintptr_t first=~uintptr_t{0},end=0;const uint32_t count=std::min(p.count,4u);
    for(uint32_t i=0;i<count;++i) {
        const auto at=reinterpret_cast<uintptr_t>(p.planes[i].data);const uint64_t rows=i?(d.height+1)/2:d.height;
        first=std::min(first,at);end=std::max<uintptr_t>(end,at+rows*p.planes[i].row_stride);
    }
    uint32_t memory=0;if(count)if(const int failed=buffer_copy(buffer,usage,reinterpret_cast<void*>(first),end-first,memory))return failed;
    *out={};out->count=count;
    for(uint32_t i=0;i<count;++i)out->planes[i]={memory+static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p.planes[i].data)-first),p.planes[i].pixel_stride,p.planes[i].row_stride};
    return 0;
}
SYSV int buffer_unlock32(void* buffer,int32_t* fence) {
    ADR_HOST("AHardwareBuffer_unlock",int (SYSV*)(void*,int32_t*));Shadow s{};
    {
        std::lock_guard<std::mutex> guard(shadows_lock);const auto it=buffer_shadows.find(buffer);
        if(it!=buffer_shadows.end()){if(!it->second.empty()){s=it->second.back();it->second.pop_back();}if(it->second.empty())buffer_shadows.erase(it);}
    }
    if(s.memory)give_back(s);
    return real(buffer,fence);
}

// ---- pictures
struct Listener {void* context;void* function;};
struct Listener32 {uint32_t context,function;};
template <class Real> int set_listener(Real real,void* reader,const Listener32* user,const char* signature) {
    if(!user)return real(reader,nullptr);
    Listener l{low(user->context),adr_arm32::host_pointer(user->function,signature)};return real(reader,&l);
}
SYSV int reader_listener(void* reader,const Listener32* user){ADR_HOST("AImageReader_setImageListener",int (SYSV*)(void*,Listener*));return set_listener(real,reader,user,"vpo");}
SYSV int reader_removed_listener(void* reader,const Listener32* user){ADR_HOST("AImageReader_setBufferRemovedListener",int (SYSV*)(void*,Listener*));return set_listener(real,reader,user,"vpoo");}
std::map<std::pair<void*,int>,std::pair<uint32_t,int32_t>>& image_copies=*new std::map<std::pair<void*,int>,std::pair<uint32_t,int32_t>>;
SYSV int image_plane(void* image,int plane,uint32_t* data,int32_t* length) {
    ADR_HOST("AImage_getPlaneData",int (SYSV*)(void*,int,void**,int32_t*));
    void* host=nullptr;int32_t bytes=0;const int r=real(image,plane,&host,&bytes);if(r || !data || !length)return r?r:-20001;  // AMEDIA_ERROR_INVALID_PARAMETER
    *length=bytes;if(fits(host)){*data=word(host);return 0;}
    std::lock_guard<std::mutex> guard(shadows_lock);auto& copy=image_copies[{image,plane}];
    if(!copy.first){Shadow s;if(!shadow(s,host,static_cast<size_t>(bytes),true,false)){image_copies.erase({image,plane});return -20000;}copy={s.memory,bytes};}
    *data=copy.first;return 0;
}
void forget_image(void* image) {
    std::vector<uint32_t> old;
    {std::lock_guard<std::mutex> guard(shadows_lock);for(auto it=image_copies.lower_bound({image,INT32_MIN});it!=image_copies.end() && it->first.first==image;it=image_copies.erase(it))old.push_back(it->second.first);}
    for(uint32_t memory:old)release(memory);
}
SYSV void image_delete(void* image){ADR_HOST("AImage_delete",void (SYSV*)(void*));forget_image(image);real(image);}
SYSV void image_delete_async(void* image,int fence){ADR_HOST("AImage_deleteAsync",void (SYSV*)(void*,int));forget_image(image);real(image,fence);}
// ARect by value: four words here, two registers there.
void decoder_crop(adr_arm32::State& s,uint64_t host) {
    adr_arm32::Arguments in(s);void* decoder=adr_arm32::object_of(in.word());uint32_t v[4];for(uint32_t& w:v)w=in.word();
    adr_arm32::set_result(s,static_cast<uint32_t>(reinterpret_cast<int (SYSV*)(void*,uint64_t,uint64_t)>(host)(decoder,v[0]|(static_cast<uint64_t>(v[1])<<32),v[2]|(static_cast<uint64_t>(v[3])<<32))));
}
void decoder_frame_rect(adr_arm32::State& s,uint64_t host) {
    struct Pair {uint64_t a,b;};adr_arm32::Arguments in(s);auto* out=in.pointer<Pair>();
    *out=reinterpret_cast<Pair (SYSV*)(void*)>(host)(adr_arm32::object_of(in.word()));
}

// ---- sensors: a list lasts as long as the process
uint32_t handle_list(void* const* list,size_t count) {
    const uint32_t memory=allocate((count+1)*4);if(!memory)return 0;
    for(size_t i=0;i<count;++i)low<uint32_t>(memory)[i]=adr_arm32::handle_of(list[i]);
    low<uint32_t>(memory)[count]=0;return memory;
}
template <class Result> Result sensor_list32(Result (SYSV* real)(void*,void* const**),void* manager,uint32_t* out) {
    void* const* list=nullptr;const Result count=real(manager,out?&list:nullptr);
    if(out && count>=0) {
        static std::mutex lock;static auto& known=*new std::map<std::vector<void*>,uint32_t>;
        const std::vector<void*> key(list,list+count);std::lock_guard<std::mutex> guard(lock);auto& slot=known[key];
        if(!slot)slot=handle_list(list,key.size());
        *out=slot;
    }
    return count;
}
SYSV int sensor_list_of(void* manager,uint32_t* out){ADR_HOST("ASensorManager_getSensorList",int (SYSV*)(void*,void* const**));return sensor_list32(real,manager,out);}
SYSV int64_t sensor_dynamic_list_of(void* manager,uint32_t* out){ADR_HOST("ASensorManager_getDynamicSensorList",int64_t (SYSV*)(void*,void* const**));return sensor_list32(real,manager,out);}

// ---- the rest of libandroid.so and libsync.so
SYSV int stats_controls(void* stats,uint32_t* out,uint32_t* count) {
    ADR_HOST("ASurfaceTransactionStats_getASurfaceControls",int (SYSV*)(void*,void***,size_t*));
    static const auto done=reinterpret_cast<void (SYSV*)(void**)>(host_of("ASurfaceTransactionStats_releaseASurfaceControls"));
    void** list=nullptr;size_t n=0;const int r=real(stats,&list,&n);if(out)*out=n?handle_list(list,n):0;
    if(count)*count=static_cast<uint32_t>(n);
    if(list && done)done(list);
    return r;
}
SYSV void stats_release(uint32_t list){release(list);}
SYSV int hint_surfaces(void* session,const uint32_t* controls,uint32_t n,const uint32_t* windows,uint32_t m) {
    ADR_HOST("APerformanceHint_setNativeSurfaces",int (SYSV*)(void*,void**,size_t,void**,size_t));auto a=objects(controls,n),b=objects(windows,m);return real(session,a.data(),n,b.data(),m);
}
SYSV void config_surfaces(void* config,const uint32_t* controls,uint32_t n,const uint32_t* windows,uint32_t m) {
    ADR_HOST("ASessionCreationConfig_setNativeSurfaces",void (SYSV*)(void*,void**,size_t,void**,size_t));auto a=objects(controls,n),b=objects(windows,m);real(config,a.data(),n,b.data(),m);
}
SYSV int thermal_thresholds(void* manager,uint32_t* out,uint32_t* count) {
    ADR_HOST("AThermal_getThermalHeadroomThresholds",int (SYSV*)(void*,const void**,size_t*));
    const void* list=nullptr;size_t n=0;const int r=real(manager,&list,&n);if(count)*count=static_cast<uint32_t>(n);
    if(!out || r)return r;
    static std::mutex lock;static uint32_t copy=0;std::lock_guard<std::mutex> guard(lock);  // the manager's, for good
    if(!fits(list)){if(!copy)copy=allocate(n*8);if(copy)std::memcpy(low(copy),list,n*8);*out=copy;}else *out=word(list);
    return r;
}
struct SyncInfo {char name[32];int32_t status;uint32_t flags,count,padding;uint64_t fences;};
SYSV uint32_t sync_info32(int fd) {
    ADR_HOST("sync_file_info",const SyncInfo* (SYSV*)(int));
    static const auto done=reinterpret_cast<void (SYSV*)(const SyncInfo*)>(host_of("sync_file_info_free"));
    const SyncInfo* info=real(fd);if(!info)return 0;
    constexpr size_t kFence=80;const size_t fences=info->count*kFence;const uint32_t memory=allocate(sizeof(SyncInfo)+fences);
    if(memory) {
        auto* to=low<SyncInfo>(memory);*to=*info;to->fences=memory+sizeof(SyncInfo);
        if(fences)std::memcpy(low(static_cast<uint32_t>(to->fences)),reinterpret_cast<const void*>(info->fences),fences);
    }
    if(done)done(info);
    return memory;
}
SYSV void sync_info_free32(uint32_t memory){release(memory);}
SYSV int net_resolve32(uint64_t network,uint32_t node,uint32_t service,uint32_t hints,uint32_t* result) {
    // The library's own C library answers; the host's side only checks which network is asked for.
    static const uint32_t resolve=word(AndroDosAppLibcSymbol("android_getaddrinfofornet"));
    ADR_HOST("android_getaddrinfofornetwork",int (SYSV*)(uint64_t,const char*,const char*,const void*,void**));
    if(!resolve)return 4;  // EAI_FAIL
    if(const int refused=real(network,nullptr,nullptr,nullptr,nullptr))return refused;
    return static_cast<int>(adr_arm32::call(resolve,node,service,hints,0u,0u,word(result)));
}

// ---- NativeActivity: the library holds its own ANativeActivity (framework_native_activity.cpp)
SYSV void activity_finish32(uint32_t a){ADR_HOST("ANativeActivity_finish",void (SYSV*)(void*));real(AndroDosActivityOfGuest(a));}
SYSV void activity_format32(uint32_t a,int32_t format){ADR_HOST("ANativeActivity_setWindowFormat",void (SYSV*)(void*,int32_t));real(AndroDosActivityOfGuest(a),format);}
SYSV void activity_flags32(uint32_t a,uint32_t add,uint32_t remove){ADR_HOST("ANativeActivity_setWindowFlags",void (SYSV*)(void*,uint32_t,uint32_t));real(AndroDosActivityOfGuest(a),add,remove);}
SYSV void activity_show32(uint32_t a,uint32_t flags){ADR_HOST("ANativeActivity_showSoftInput",void (SYSV*)(void*,uint32_t));real(AndroDosActivityOfGuest(a),flags);}
SYSV void activity_hide32(uint32_t a,uint32_t flags){ADR_HOST("ANativeActivity_hideSoftInput",void (SYSV*)(void*,uint32_t));real(AndroDosActivityOfGuest(a),flags);}

// ---- EGL
SYSV uint32_t egl_proc_address(const char* name);
template <class Call> uint32_t egl_configs(uint32_t* out,int32_t size,int32_t* count,Call call) {
    int32_t n=0;std::vector<void*> configs(out && size>0?static_cast<size_t>(size):0);
    const uint32_t r=call(out?configs.data():nullptr,count?&n:nullptr);
    if(!r)return r;
    if(count)*count=n;
    for(size_t i=0;i<configs.size() && static_cast<int32_t>(i)<n;++i)out[i]=adr_arm32::handle_of(configs[i]);
    return r;
}
SYSV uint32_t egl_choose(void* display,const int32_t* attributes,uint32_t* out,int32_t size,int32_t* count) {
    ADR_HOST("eglChooseConfig",uint32_t (SYSV*)(void*,const int32_t*,void**,int32_t,int32_t*));return egl_configs(out,size,count,[&](void** o,int32_t* n){return real(display,attributes,o,size,n);});
}
SYSV uint32_t egl_get_configs(void* display,uint32_t* out,int32_t size,int32_t* count) {
    ADR_HOST("eglGetConfigs",uint32_t (SYSV*)(void*,void**,int32_t,int32_t*));return egl_configs(out,size,count,[&](void** o,int32_t* n){return real(display,o,size,n);});
}

// ---- OpenGL ES
#define ADR_GL(name,type) static const auto name##_=reinterpret_cast<type>(host_of(#name))
SYSV void gl_shader_source(uint32_t shader,int32_t count,const uint32_t* text,const int32_t* lengths) {
    ADR_HOST("glShaderSource",void (SYSV*)(uint32_t,int32_t,const char* const*,const int32_t*));real(shader,count,wide<const char>(text,count>0?static_cast<size_t>(count):0).data(),lengths);
}
template <int Which> SYSV uint32_t gl_create_program(uint32_t type,int32_t count,const uint32_t* text) {
    ADR_HOST(Which?"glCreateShaderProgramvEXT":"glCreateShaderProgramv",uint32_t (SYSV*)(uint32_t,int32_t,const char* const*));return real(type,count,wide<const char>(text,count>0?static_cast<size_t>(count):0).data());
}
SYSV void gl_uniform_indices(uint32_t program,int32_t count,const uint32_t* names,uint32_t* out) {
    ADR_HOST("glGetUniformIndices",void (SYSV*)(uint32_t,int32_t,const char* const*,uint32_t*));real(program,count,wide<const char>(names,count>0?static_cast<size_t>(count):0).data(),out);
}
SYSV void gl_varyings(uint32_t program,int32_t count,const uint32_t* names,uint32_t mode) {
    ADR_HOST("glTransformFeedbackVaryings",void (SYSV*)(uint32_t,int32_t,const char* const*,uint32_t));real(program,count,wide<const char>(names,count>0?static_cast<size_t>(count):0).data(),mode);
}
SYSV void gl_multi_elements(uint32_t mode,const int32_t* counts,uint32_t type,const uint32_t* indices,int32_t n) {
    ADR_HOST("glMultiDrawElementsEXT",void (SYSV*)(uint32_t,const int32_t*,uint32_t,const void* const*,int32_t));real(mode,counts,type,wide<const void>(indices,n>0?static_cast<size_t>(n):0).data(),n);
}
SYSV void gl_multi_elements_base(uint32_t mode,const int32_t* counts,uint32_t type,const uint32_t* indices,int32_t n,const int32_t* base) {
    ADR_HOST("glMultiDrawElementsBaseVertexEXT",void (SYSV*)(uint32_t,const int32_t*,uint32_t,const void* const*,int32_t,const int32_t*));real(mode,counts,type,wide<const void>(indices,n>0?static_cast<size_t>(n):0).data(),n,base);
}
// Pointers that the library itself gave: the client's arrays, the debug callback's data.
SYSV void gl_attrib_pointer(uint32_t index,uint32_t name,uint32_t* out) {
    ADR_HOST("glGetVertexAttribPointerv",void (SYSV*)(uint32_t,uint32_t,void**));void* p=out?low(*out):nullptr;real(index,name,out?&p:nullptr);if(out)*out=word(p);
}
template <int Which> SYSV void gl_pointer(uint32_t name,uint32_t* out) {
    ADR_HOST(Which?"glGetPointervKHR":"glGetPointerv",void (SYSV*)(uint32_t,void**));void* p=out?low(*out):nullptr;real(name,out?&p:nullptr);if(out)*out=word(p);
}
// Mapped buffers, by the host's address.
constexpr uint32_t kMapRead=1,kMapWrite=2,kInvalidateRange=4,kInvalidateBuffer=8,kFlushExplicit=16,kUnsynchronized=32,kPersistent=64;
std::unordered_map<void*,Shadow>& mapped=*new std::unordered_map<void*,Shadow>;
void* mapped_at(uint32_t target) {
    ADR_GL(glGetBufferPointerv,void (SYSV*)(uint32_t,uint32_t,void**));ADR_GL(glGetBufferPointervOES,void (SYSV*)(uint32_t,uint32_t,void**));
    void* p=nullptr;const auto get=glGetBufferPointerv_?glGetBufferPointerv_:glGetBufferPointervOES_;if(get)get(target,0x88BD,&p);  // GL_BUFFER_MAP_POINTER
    return p;
}
uint32_t gl_lend(uint32_t target,void* host,size_t bytes,bool read,bool write) {
    if(!host || fits(host))return word(host);
    Shadow s;
    if(!shadow(s,host,bytes,read,write)){ADR_GL(glUnmapBuffer,uint8_t (SYSV*)(uint32_t));if(glUnmapBuffer_)glUnmapBuffer_(target);return 0;}
    s.bytes=bytes;uint32_t old=0;
    // One that is still there was unmapped by glBufferData or glDeleteBuffers.
    {std::lock_guard<std::mutex> guard(shadows_lock);auto& slot=mapped[host];old=slot.memory;slot=s;}
    release(old);return s.memory;
}
template <int Which> SYSV uint32_t gl_map_range(uint32_t target,int64_t offset,int64_t length,uint32_t access) {
    ADR_HOST(Which?"glMapBufferRangeEXT":"glMapBufferRange",void* (SYSV*)(uint32_t,int64_t,int64_t,uint32_t));
    if(access&kPersistent){adr_bionic::log_line("ANDRODOS_ARM a buffer that stays mapped is not given to 32-bit code");return 0;}
    const bool discard=(access&(kInvalidateRange|kInvalidateBuffer))!=0,flushes=(access&kFlushExplicit)!=0;
    // What the library does not write must stay as it was, so the copy starts with what is there.
    return gl_lend(target,real(target,offset,length,discard || (access&kUnsynchronized)?access:access|kMapRead),static_cast<size_t>(length),!discard,(access&kMapWrite)!=0 && !flushes);
}
SYSV uint32_t gl_map_all(uint32_t target,uint32_t access) {
    ADR_HOST("glMapBufferOES",void* (SYSV*)(uint32_t,uint32_t));ADR_GL(glGetBufferParameteriv,void (SYSV*)(uint32_t,uint32_t,int32_t*));
    int32_t bytes=0;glGetBufferParameteriv_(target,0x8764,&bytes);  // GL_BUFFER_SIZE; the access can only be GL_WRITE_ONLY_OES
    return gl_lend(target,real(target,access),static_cast<size_t>(bytes),true,true);
}
template <int Which> SYSV void gl_flush_range(uint32_t target,int64_t offset,int64_t length) {
    ADR_HOST(Which?"glFlushMappedBufferRangeEXT":"glFlushMappedBufferRange",void (SYSV*)(uint32_t,int64_t,int64_t));void* host=mapped_at(target);
    {
        std::lock_guard<std::mutex> guard(shadows_lock);const auto it=mapped.find(host);
        if(host && it!=mapped.end() && offset>=0 && length>=0 && static_cast<uint64_t>(offset+length)<=it->second.bytes)std::memcpy(static_cast<char*>(host)+offset,low<char>(it->second.memory)+offset,static_cast<size_t>(length));
    }
    real(target,offset,length);
}
template <int Which> SYSV uint32_t gl_unmap(uint32_t target) {
    ADR_HOST(Which?"glUnmapBufferOES":"glUnmapBuffer",uint8_t (SYSV*)(uint32_t));void* host=mapped_at(target);Shadow s{};
    {std::lock_guard<std::mutex> guard(shadows_lock);const auto it=mapped.find(host);if(host && it!=mapped.end()){s=it->second;mapped.erase(it);}}
    if(s.memory)give_back(s);
    return real(target);
}
SYSV void gl_buffer_pointer(uint32_t target,uint32_t name,uint32_t* out) {
    if(name!=0x88BD || !out)return;
    void* host=mapped_at(target);std::lock_guard<std::mutex> guard(shadows_lock);const auto it=mapped.find(host);*out=host && it!=mapped.end()?it->second.memory:word(host);
}
#undef ADR_GL

// ---- the table
SYSV uint32_t vk_proc_address32(void* instance,const char* name);
struct Own {const char* name;const void* function;const char* signature;};
#define ADR_OWN(name,function,signature) {name,reinterpret_cast<const void*>(static_cast<decltype(&function)>(&function)),signature}
const Own kOwn[]={
    ADR_OWN("ANativeWindow_lock",window_lock,"iopp"),ADR_OWN("ANativeWindow_unlockAndPost",window_post,"io"),
    ADR_OWN("AndroidBitmap_lockPixels",bitmap_lock32,"iELp"),ADR_OWN("AndroidBitmap_unlockPixels",bitmap_unlock32,"iEL"),
    ADR_OWN("AAsset_getBuffer",asset_buffer,"uo"),ADR_OWN("AAsset_close",asset_close,"vo"),
    ADR_OWN("AHardwareBuffer_lock",buffer_lock32,"iolipp"),ADR_OWN("AHardwareBuffer_lockAndGetInfo",buffer_lock_info32,"iolipppp"),
    ADR_OWN("AHardwareBuffer_lockPlanes",buffer_lock_planes32,"iolipp"),ADR_OWN("AHardwareBuffer_unlock",buffer_unlock32,"iop"),
    ADR_OWN("AImageReader_setImageListener",reader_listener,"iop"),ADR_OWN("AImageReader_setBufferRemovedListener",reader_removed_listener,"iop"),
    ADR_OWN("AImage_getPlaneData",image_plane,"ioipp"),ADR_OWN("AImage_delete",image_delete,"vo"),ADR_OWN("AImage_deleteAsync",image_delete_async,"voi"),
    ADR_OWN("ASensorManager_getSensorList",sensor_list_of,"iop"),ADR_OWN("ASensorManager_getDynamicSensorList",sensor_dynamic_list_of,"nop"),
    ADR_OWN("ASurfaceTransactionStats_getASurfaceControls",stats_controls,"vopp"),ADR_OWN("ASurfaceTransactionStats_releaseASurfaceControls",stats_release,"vu"),
    ADR_OWN("APerformanceHint_setNativeSurfaces",hint_surfaces,"iopupu"),ADR_OWN("ASessionCreationConfig_setNativeSurfaces",config_surfaces,"vopupu"),
    ADR_OWN("AThermal_getThermalHeadroomThresholds",thermal_thresholds,"iopp"),ADR_OWN("sync_file_info",sync_info32,"ui"),ADR_OWN("sync_file_info_free",sync_info_free32,"vu"),
    ADR_OWN("android_getaddrinfofornetwork",net_resolve32,"iluuup"),
    ADR_OWN("ANativeActivity_finish",activity_finish32,"vu"),ADR_OWN("ANativeActivity_setWindowFormat",activity_format32,"vui"),ADR_OWN("ANativeActivity_setWindowFlags",activity_flags32,"vuii"),
    ADR_OWN("ANativeActivity_showSoftInput",activity_show32,"vui"),ADR_OWN("ANativeActivity_hideSoftInput",activity_hide32,"vui"),
    ADR_OWN("eglGetProcAddress",egl_proc_address,"up"),ADR_OWN("eglChooseConfig",egl_choose,"ioppip"),ADR_OWN("eglGetConfigs",egl_get_configs,"iopip"),
    ADR_OWN("glShaderSource",gl_shader_source,"viipp"),ADR_OWN("glCreateShaderProgramv",gl_create_program<0>,"iiip"),ADR_OWN("glCreateShaderProgramvEXT",gl_create_program<1>,"iiip"),
    ADR_OWN("glGetUniformIndices",gl_uniform_indices,"viipp"),ADR_OWN("glTransformFeedbackVaryings",gl_varyings,"viipi"),
    ADR_OWN("glMultiDrawElementsEXT",gl_multi_elements,"vipipi"),ADR_OWN("glMultiDrawElementsBaseVertexEXT",gl_multi_elements_base,"vipipip"),
    ADR_OWN("glGetVertexAttribPointerv",gl_attrib_pointer,"viip"),ADR_OWN("glGetPointerv",gl_pointer<0>,"vip"),ADR_OWN("glGetPointervKHR",gl_pointer<1>,"vip"),
    ADR_OWN("glMapBufferRange",gl_map_range<0>,"uinni"),ADR_OWN("glMapBufferRangeEXT",gl_map_range<1>,"uinni"),ADR_OWN("glMapBufferOES",gl_map_all,"uii"),
    ADR_OWN("glFlushMappedBufferRange",gl_flush_range<0>,"vinn"),ADR_OWN("glFlushMappedBufferRangeEXT",gl_flush_range<1>,"vinn"),
    ADR_OWN("glUnmapBuffer",gl_unmap<0>,"zi"),ADR_OWN("glUnmapBufferOES",gl_unmap<1>,"zi"),
    ADR_OWN("glGetBufferPointerv",gl_buffer_pointer,"viip"),ADR_OWN("glGetBufferPointervOES",gl_buffer_pointer,"viip"),
    ADR_OWN("vkGetInstanceProcAddr",vk_proc_address32,"uop"),
};
#undef ADR_OWN
// Signatures for what the headers do not say: events and data that have one layout, and Vulkan's six.
const std::pair<const char*,const char*> kMore[]={
    {"ALooper_pollOnce","iippN"},{"ALooper_pollAll","iippN"},{"ASensorEventQueue_getEvents","nopu"},
    {"vkEnumerateInstanceVersion","ip"},{"vkEnumerateInstanceExtensionProperties","ippp"},{"vkEnumerateInstanceLayerProperties","ipp"},{"vkCreateInstance","ippO"},{"vkDestroyInstance","vop"},
};
constexpr std::pair<std::string_view,const char*> kSignatures[]={
#include "arm32_signatures.inc"
};
const char* signature_of(const char* name) {
    for(const auto& m:kMore)if(!std::strcmp(m.first,name))return m.second;
    const auto* found=std::lower_bound(std::begin(kSignatures),std::end(kSignatures),std::string_view(name),[](const auto& a,std::string_view b){return a.first<b;});
    return found!=std::end(kSignatures) && found->first==name?found->second:nullptr;
}
}  // namespace ndk32
#include "sles_arm32.inc"
namespace ndk32 {
// What a library gets for a function (or an SL_IID_ variable) of the host's that its search found.
void* for_library(const char* name,void* host) {
    if(!host)return nullptr;
    if(void* sound=sles32::for_library(name,host))return sound;
    uint32_t address=0;
    for(const auto& own:kOwn)if(!std::strcmp(own.name,name)) {
        {std::lock_guard<std::mutex> guard(hosts_lock);hosts[name]=host;}
        address=adr_arm32::host_function(own.function,own.signature);break;
    }
    const auto handler=!std::strcmp(name,"AImageDecoder_setCrop")?&decoder_crop:!std::strcmp(name,"AImageDecoderFrameInfo_getFrameRect")?&decoder_frame_rect:nullptr;
    if(handler){static std::mutex lock;static auto& known=*new std::map<void*,uint32_t>;std::lock_guard<std::mutex> guard(lock);auto& slot=known[host];if(!slot)slot=adr_arm32::guest_function(handler,reinterpret_cast<uint64_t>(host));address=slot;}
    if(!address)if(const char* signature=signature_of(name))address=adr_arm32::host_function(host,signature);
    if(!address)adr_bionic::log_line("ANDRODOS_ARM %s is not known to 32-bit code yet",name);
    return low(address);
}
SYSV uint32_t egl_proc_address(const char* name) {
    ADR_HOST("eglGetProcAddress",void* (SYSV*)(const char*));
    return name?word(for_library(name,real(name))):0;
}
SYSV uint32_t vk_proc_address32(void* instance,const char* name) {
    ADR_HOST("vkGetInstanceProcAddr",void* (SYSV*)(void*,const char*));
    return name?word(for_library(name,real(instance,name))):0;
}
#undef ADR_HOST
}  // namespace ndk32
