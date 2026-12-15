// SPDX-License-Identifier: Apache-2.0
// A5 milestone 2 (art/framework/GPU-HOST.md): the EGL and GLES entry points
// HWUI's GL pipeline calls (EglManager, SkiaOpenGLPipeline, RenderThread,
// GLUtils), implemented over ANGLE's EGL on Direct3D 11 - the part of
// Android's libEGL that loads the driver and gives it the app's windows.
//
// - eglGetDisplay(EGL_DEFAULT_DISPLAY) is ANGLE's D3D11 platform display on
//   the adapter this process selected (gpu_select.h: the hardware adapter
//   the automatic selection self-checked, or WARP for ANDRODOS_GPU=warp). It
//   is a display of its own, apart from the window presenter's
//   (gpu_present.cpp), so either can terminate without the other.
// - A window surface (eglCreateWindowSurface over HWUI's ANativeWindow,
//   hwui_window.cpp) is an ANGLE pbuffer of the window's buffer size: HWUI's
//   SkiaOpenGLPipeline draws into its framebuffer 0 as into a window's. Its
//   swap reads the finished frame back and queues it to the window's buffer
//   queue, as Android's EGL queues the buffer it rendered: the compositor then
//   presents it (gpu_present.cpp). The next frame gets the queue's new size
//   after a resize, as a dequeued buffer would.
// - Every other call goes to ANGLE. The display extensions are the ones this
//   layer implements or passes through unchanged; Android-only ones (native
//   fence fds, buffer age, partial update, colour spaces) are not offered, so
//   HWUI takes its paths without them.
// - Device loss (A5 milestone 3): contexts are robust (reset notification).
//   A swap that finds the device lost (GL reset status, Direct3D removed
//   device) reports it once (ANDRODOS_GPU_LOST), tells the activity host to
//   draw every window in software from then on (HostActivityLauncher.gpuLost),
//   and answers EGL_BAD_SURFACE, which HWUI takes as "halt rendering on this
//   surface" instead of aborting; later EGL calls succeed without drawing.
#include "gpu_egl.h"
#include "hwui_gpu.h"
#include "frame_clock.h"
#include "framework_gpu.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES3/gl3.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include <system/window.h>
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/GrTypes.h"
#include "renderthread/CanvasContext.h"
#include "FrameInfo.h"
#include "gpu_frame.h"
#include "shader_cache.h"

namespace {
using namespace androdos_gpu;
constexpr EGLint kDebugLayersEnabled=0x3451;  // EGL_PLATFORM_ANGLE_DEBUG_LAYERS_ENABLED_ANGLE
constexpr EGLint kFeatureOverridesEnabled=0x3466;  // EGL_FEATURE_OVERRIDES_ENABLED_ANGLE
// ANGLE's D3D11 backend reads index data from a buffer's system-memory copy
// (index ranges, translated or streamed indices). It frees an idle copy and
// later re-creates it from storage the CPU cannot map: Skia's Ganesh then
// faulted in an indexed draw of glyph quads on HWUI's second frame (a
// 168-byte copy from address 0, runs 47897646036, 47913143607 and
// 47916287257). This ANGLE workaround keeps the system-memory copies.
const char* const kAngleFeatures[]={"useSystemMemoryForConstantBuffers",nullptr};
struct Angle {
    bool loaded=false,usable=false;Egl egl;bool warp=false;
    EGLDisplay display=EGL_NO_DISPLAY;std::string adapter;
    decltype(&eglGetConfigAttrib) getConfigAttrib=nullptr;
    decltype(&eglGetCurrentContext) getCurrentContext=nullptr;
    decltype(&eglGetCurrentDisplay) getCurrentDisplay=nullptr;
    decltype(&eglGetCurrentSurface) getCurrentSurface=nullptr;
    decltype(&eglQueryContext) queryContext=nullptr;
    decltype(&eglSurfaceAttrib) surfaceAttrib=nullptr;
    PFNEGLCREATESYNCKHRPROC createSync=nullptr;PFNEGLDESTROYSYNCKHRPROC destroySync=nullptr;
    PFNEGLCLIENTWAITSYNCKHRPROC clientWaitSync=nullptr;PFNEGLWAITSYNCKHRPROC waitSync=nullptr;
    // GLES entry points HWUI calls directly, and the readback.
    decltype(&glBindFramebuffer) bindFramebuffer=nullptr;decltype(&glCheckFramebufferStatus) checkFramebufferStatus=nullptr;
    decltype(&glDrawBuffers) drawBuffers=nullptr;decltype(&glFlush) flush=nullptr;decltype(&glGetError) getError=nullptr;
    decltype(&glGetIntegerv) getIntegerv=nullptr;decltype(&glGetString) getString=nullptr;decltype(&glReadBuffer) readBuffer=nullptr;
    decltype(&glReadPixels) readPixels=nullptr;decltype(&glPixelStorei) pixelStorei=nullptr;
    std::string extensions;
    bool robust=false;  // EGL_EXT_create_context_robustness: contexts report a reset
    int64_t display_ns=0;  // A6: opening the display
};
std::mutex angle_lock;
Angle& angle(){static Angle* instance=new Angle;return *instance;}  // process lifetime
// A6 shader time: HWUI's scope, printed with the presenter's at process end.
void report_shader_times(){print_shader_times("hwui",kScopeHwui,angle().display_ns);}
template<typename T> bool from_egl(Angle& a,const char* name,T& slot){slot=reinterpret_cast<T>(GetProcAddress(a.egl.egl,name));return slot!=nullptr;}
template<typename T> bool from_gles(Angle& a,const char* name,T& slot){slot=reinterpret_cast<T>(GetProcAddress(a.egl.gles,name));return slot!=nullptr;}
// Loads ANGLE once (the staged copies beside this module) and opens the display.
Angle* ready() {
    auto& a=angle();std::lock_guard<std::mutex> hold(angle_lock);
    if(a.loaded)return a.usable?&a:nullptr;
    a.loaded=true;
    if(!gpu_selected() || lost())return nullptr;
    if(!load_egl(a.egl))return nullptr;
    if(!(from_egl(a,"eglGetConfigAttrib",a.getConfigAttrib) && from_egl(a,"eglGetCurrentContext",a.getCurrentContext) &&
         from_egl(a,"eglGetCurrentDisplay",a.getCurrentDisplay) && from_egl(a,"eglGetCurrentSurface",a.getCurrentSurface) &&
         from_egl(a,"eglQueryContext",a.queryContext) && from_egl(a,"eglSurfaceAttrib",a.surfaceAttrib)))return nullptr;
    if(!(from_gles(a,"glBindFramebuffer",a.bindFramebuffer) && from_gles(a,"glCheckFramebufferStatus",a.checkFramebufferStatus) &&
         from_gles(a,"glDrawBuffers",a.drawBuffers) && from_gles(a,"glFlush",a.flush) && from_gles(a,"glGetError",a.getError) &&
         from_gles(a,"glGetIntegerv",a.getIntegerv) && from_gles(a,"glGetString",a.getString) && from_gles(a,"glReadBuffer",a.readBuffer) &&
         from_gles(a,"glReadPixels",a.readPixels) && from_gles(a,"glPixelStorei",a.pixelStorei)))return nullptr;
    a.createSync=reinterpret_cast<PFNEGLCREATESYNCKHRPROC>(a.egl.getProcAddress("eglCreateSyncKHR"));
    a.destroySync=reinterpret_cast<PFNEGLDESTROYSYNCKHRPROC>(a.egl.getProcAddress("eglDestroySyncKHR"));
    a.clientWaitSync=reinterpret_cast<PFNEGLCLIENTWAITSYNCKHRPROC>(a.egl.getProcAddress("eglClientWaitSyncKHR"));
    a.waitSync=reinterpret_cast<PFNEGLWAITSYNCKHRPROC>(a.egl.getProcAddress("eglWaitSyncKHR"));
    // ANGLE keeps one display per attribute list: the debug-layer attribute
    // (its default) makes this display distinct from the presenter's.
    // eglGetPlatformDisplay (EGL 1.5) takes the feature list (a pointer).
    using GetPlatformDisplay=EGLDisplay (EGLAPIENTRY*)(EGLenum,void*,const EGLAttrib*);
    auto get_platform_display=reinterpret_cast<GetPlatformDisplay>(GetProcAddress(a.egl.egl,"eglGetPlatformDisplay"));
    if(!get_platform_display)return nullptr;
    {
        // The adapter the selection self-checked (by LUID for hardware).
        const auto& choice=selected();const bool warp=choice.device==Device::Warp;
        std::vector<EGLAttrib> attributes;platform_attributes(choice,warp,attributes);
        attributes.insert(attributes.end(),{kDebugLayersEnabled,EGL_FALSE,kFeatureOverridesEnabled,reinterpret_cast<EGLAttrib>(kAngleFeatures),EGL_NONE});
        const int64_t opening=steady_ns();
        EGLDisplay display=get_platform_display(kPlatformAngle,EGL_DEFAULT_DISPLAY,attributes.data());
        EGLint major=0,minor=0;
        if(display!=EGL_NO_DISPLAY && a.egl.initialize(display,&major,&minor)){a.display=display;a.warp=warp;a.display_ns=steady_ns()-opening;}
        else {
            const EGLint error=a.egl.getError();
            std::vector<intptr_t> named(attributes.begin(),attributes.begin()+(attributes.size()-5));  // without the debug and feature attributes
            emit("ANDRODOS_GPU_HWUI_EGL_ERROR=%s 0x%x attributes=[%s] %s",warp?"warp":"hardware",static_cast<unsigned>(error),attribute_names(named).c_str(),angle_versions(a.egl).c_str());
        }
    }
    if(a.display==EGL_NO_DISPLAY)return nullptr;
    a.adapter=adapter_of(a.egl,a.display);
    // The extensions HWUI looks for that this layer offers.
    const std::string offered=text(a.egl.queryString(a.display,EGL_EXTENSIONS));
    auto has=[&](const char* name){const std::string padded=" "+offered+" ";return padded.find(std::string(" ")+name+" ")!=std::string::npos;};
    a.extensions="EGL_KHR_swap_buffers_with_damage";  // swap of the window surfaces below
    for(const char* name:{"EGL_KHR_no_config_context","EGL_KHR_surfaceless_context","EGL_KHR_fence_sync","EGL_KHR_wait_sync",
                          "EGL_KHR_create_context","EGL_KHR_get_all_proc_addresses"})
        if(has(name)){a.extensions+=' ';a.extensions+=name;}
    a.robust=has("EGL_EXT_create_context_robustness");
    // A6 shader cache: Android's EGL blob cache for this display (shader_cache.h).
    ShaderCache::get().attach(a.display,offered.c_str(),a.egl.getProcAddress("eglSetBlobCacheFuncsANDROID"));
    ShaderCache::get().set_file_from_app_id();
    a.usable=true;
    hwui_shader_report.store(&report_shader_times);
    return &a;
}
// A6 frame stages (art/framework/GPU-HOST.md "Frame stages"): the times of
// the frame being swapped on this thread, marked by HWUI's GL pipeline
// (windows-hwui-gpu.patch: before Skia's flush, and at the swap with the
// frame's FrameInfo).
struct FrameMarks{int64_t flush=0,swap=0,ui_start=0,ui_end=0,sync_start=0,draw_start=0;};
thread_local FrameMarks marks;
// A window surface: an ANGLE pbuffer of the window's buffer size.
constexpr uint32_t kWindowSurface=0x57534631;  // 'WSF1'
struct WindowSurface{uint32_t magic=kWindowSurface;EGLDisplay display=EGL_NO_DISPLAY;EGLConfig config=nullptr;EGLSurface pbuffer=EGL_NO_SURFACE;
    ANativeWindow* window=nullptr;int width=0,height=0;uint64_t swaps=0;int id=0;std::vector<uint32_t> rgba,bgra;
    LARGE_INTEGER frame_start{};  // when HWUI began the frame (its EGL_WIDTH query)
    ID3D11Texture2D* target=nullptr;};  // A6: the texture the pbuffer draws into (shared frames)
std::mutex surfaces_lock;std::set<WindowSurface*> surfaces;std::atomic<int> next_surface{1};std::atomic<uint64_t> total_swaps{0};
WindowSurface* window_surface(EGLSurface surface) {
    auto* w=static_cast<WindowSurface*>(surface);
    std::lock_guard<std::mutex> hold(surfaces_lock);
    return surfaces.count(w)?w:nullptr;
}
EGLSurface angle_surface(EGLSurface surface){auto* w=window_surface(surface);return w?w->pbuffer:surface;}
// Errors this layer reports itself (eglGetError returns and clears them).
thread_local EGLint own_error=EGL_SUCCESS;thread_local bool own_error_set=false;
void set_error(EGLint error){own_error=error;own_error_set=true;}
EGLSurface make_pbuffer(Angle& a,EGLDisplay display,EGLConfig config,int width,int height) {
    const EGLint attributes[]={EGL_WIDTH,width,EGL_HEIGHT,height,EGL_NONE};
    return a.egl.createPbufferSurface(display,config,attributes);
}
// A6 shared frames (gpu_frame.h; art/framework/GPU-HOST.md "Shared frames").
// HWUI's window surfaces draw into textures of this display's Direct3D 11
// device (pbuffers from client buffers, EGL_ANGLE_d3d_texture_client_buffer);
// at the swap the frame is copied on the GPU into a slot shared with the
// presenter, and the slot is queued to the window instead of pixels.
constexpr EGLenum kD3DTextureAngle=0x33A3;  // EGL_D3D_TEXTURE_ANGLE
constexpr GUID kIidKeyedMutex={0x9d8e1289,0xd7b3,0x465f,{0x81,0x26,0x25,0x0e,0x34,0x9a,0xf8,0x5d}};
constexpr GUID kIidDxgiResource={0x035f3ab4,0x482e,0x4e50,{0xb4,0x1f,0x8a,0x7f,0x8b,0xd8,0x96,0x0b}};
constexpr size_t kMaxSlots=8;  // frames held by layers and the presenter at once, all windows
// A full pool waits for a slot as BufferQueue's dequeueBuffer waits for a
// buffer: the presenter's queued presents and the windows' previous frames
// let theirs go within a frame or two (KeePassDX, run 49553061531: 2 of 8820
// swaps found all eight held and were read back). Bounded: past it the frame
// is read back as before.
constexpr auto kSlotWait=std::chrono::milliseconds(1000);
struct Slot{ID3D11Texture2D* texture=nullptr;IDXGIKeyedMutex* mutex=nullptr;HANDLE share=nullptr;int width=0,height=0;uint64_t id=0;bool in_use=false;};
struct Shared {
    bool usable=false,bottom_up=true;std::string reason="not-checked";
    ID3D11Device* device=nullptr;ID3D11DeviceContext* context=nullptr;  // the display's (ANGLE's) device
    using FromClientBuffer=EGLSurface (EGLAPIENTRY*)(EGLDisplay,EGLenum,EGLClientBuffer,EGLConfig,const EGLint*);
    FromClientBuffer from_client_buffer=nullptr;
    std::mutex lock;std::vector<Slot*> slots;uint64_t next_slot=1;  // slots: made and destroyed on the RenderThread
    std::condition_variable freed;  // a slot was given back
};
Shared& shared(){static Shared* instance=new Shared;return *instance;}  // process lifetime
ID3D11Texture2D* make_texture(ID3D11Device* device,int width,int height,bool keyed) {
    D3D11_TEXTURE2D_DESC desc{};desc.Width=static_cast<UINT>(width);desc.Height=static_cast<UINT>(height);desc.MipLevels=1;desc.ArraySize=1;
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.SampleDesc.Count=1;desc.Usage=D3D11_USAGE_DEFAULT;
    desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;desc.MiscFlags=keyed?D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX:0;
    ID3D11Texture2D* texture=nullptr;
    return SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&texture))?texture:nullptr;
}
void destroy_slot(Slot* slot){if(slot->mutex)slot->mutex->Release();if(slot->texture)slot->texture->Release();delete slot;}
Slot* make_slot(Shared& s,int width,int height) {
    auto* slot=new Slot;slot->width=width;slot->height=height;slot->texture=make_texture(s.device,width,height,true);
    IDXGIResource* resource=nullptr;
    if(slot->texture && SUCCEEDED(slot->texture->QueryInterface(kIidDxgiResource,reinterpret_cast<void**>(&resource))) && resource){resource->GetSharedHandle(&slot->share);resource->Release();}
    if(slot->texture)slot->texture->QueryInterface(kIidKeyedMutex,reinterpret_cast<void**>(&slot->mutex));
    if(!slot->texture || !slot->mutex || !slot->share){destroy_slot(slot);return nullptr;}
    slot->id=s.next_slot++;return slot;
}
// RenderThread: a free slot of the frame's size (free ones of another size
// go: the window was resized); while every slot is held, waits up to
// kSlotWait for one to be given back; null past that (or if none can be made).
Slot* take_slot(Shared& s,int width,int height) {
    std::unique_lock<std::mutex> hold(s.lock);
    const auto deadline=std::chrono::steady_clock::now()+kSlotWait;
    for(;;) {
        for(auto* slot:s.slots)if(!slot->in_use && slot->width==width && slot->height==height){slot->in_use=true;return slot;}
        for(auto it=s.slots.begin();it!=s.slots.end();) {
            if(!(*it)->in_use && ((*it)->width!=width || (*it)->height!=height)){destroy_slot(*it);it=s.slots.erase(it);}else ++it;
        }
        if(s.slots.size()<kMaxSlots) {
            Slot* slot=make_slot(s,width,height);if(!slot)return nullptr;
            slot->in_use=true;s.slots.push_back(slot);return slot;
        }
        const auto any_free=[&]{for(auto* slot:s.slots)if(!slot->in_use)return true;return false;};
        if(!s.freed.wait_until(hold,deadline,any_free))return nullptr;
    }
}
void give_back(Slot* slot) {
    auto& s=shared();
    {std::lock_guard<std::mutex> hold(s.lock);slot->in_use=false;}
    s.freed.notify_all();
}
// Any thread: the frame's last reference is gone; its slot can take another.
void recycle_frame(AndroDosGpuFrame* frame){give_back(static_cast<Slot*>(frame->owner));delete frame;}
// A window surface's pbuffer: over a texture of its own when frames are
// shared, else a plain pbuffer (frames read back).
EGLSurface make_window_pbuffer(Angle& a,WindowSurface& w,int width,int height,ID3D11Texture2D** target) {
    *target=nullptr;auto& s=shared();
    if(s.usable) {
        if(ID3D11Texture2D* texture=make_texture(s.device,width,height,false)) {
            const EGLint attributes[]={EGL_NONE};
            EGLSurface pbuffer=s.from_client_buffer(w.display,kD3DTextureAngle,reinterpret_cast<EGLClientBuffer>(texture),w.config,attributes);
            if(pbuffer!=EGL_NO_SURFACE){*target=texture;return pbuffer;}
            static std::atomic<bool> reported{false};
            if(!reported.exchange(true))emit("ANDRODOS_GPU_FRAME_PATH_ERROR=client-buffer-pbuffer 0x%x",static_cast<unsigned>(a.egl.getError()));
            texture->Release();
        }
    }
    return make_pbuffer(a,w.display,w.config,width,height);
}
// The install check (main thread, a context of this display current on
// `current`): whether frames can be shared, and which way up a client-buffer
// texture holds a frame (a frame cleared blue with its bottom half red: is
// the texture's first row red?).
void check_shared(Angle& a,EGLConfig config,EGLContext context,EGLSurface current) {
    auto& s=shared();
    const std::string offered=text(a.egl.queryString(a.display,EGL_EXTENSIONS));
    if(!has_extension(offered.c_str(),"EGL_ANGLE_d3d_texture_client_buffer")){s.reason="no-client-buffer-extension";return;}
    EGLAttrib device=0,d3d=0;
    if(!(a.egl.queryDisplayAttrib(a.display,kDeviceExt,&device) && device && a.egl.queryDeviceAttrib(reinterpret_cast<EGLDeviceEXT>(device),kD3D11DeviceAngle,&d3d) && d3d)){s.reason="no-d3d11-device";return;}
    s.device=reinterpret_cast<ID3D11Device*>(d3d);s.device->GetImmediateContext(&s.context);
    s.from_client_buffer=reinterpret_cast<Shared::FromClientBuffer>(GetProcAddress(a.egl.egl,"eglCreatePbufferFromClientBuffer"));
    if(!s.context || !s.from_client_buffer){s.reason="no-client-buffer-entry";return;}
    if(Slot* probe=make_slot(s,4,4))destroy_slot(probe);else{s.reason="no-shared-keyed-mutex-texture";return;}
    using ClearColor=void (*)(float,float,float,float);using Clear=void (*)(unsigned);using Enable=void (*)(unsigned);
    using Scissor=void (*)(int,int,int,int);using Finish=void (*)();
    auto clear_color=reinterpret_cast<ClearColor>(a.egl.getProcAddress("glClearColor"));auto clear=reinterpret_cast<Clear>(a.egl.getProcAddress("glClear"));
    auto enable=reinterpret_cast<Enable>(a.egl.getProcAddress("glEnable"));auto disable=reinterpret_cast<Enable>(a.egl.getProcAddress("glDisable"));
    auto scissor=reinterpret_cast<Scissor>(a.egl.getProcAddress("glScissor"));auto finish=reinterpret_cast<Finish>(a.egl.getProcAddress("glFinish"));
    if(!clear_color || !clear || !enable || !disable || !scissor || !finish){s.reason="no-gl-entry";return;}
    ID3D11Texture2D* texture=make_texture(s.device,4,4,false);
    const EGLint attributes[]={EGL_NONE};
    EGLSurface pbuffer=texture?s.from_client_buffer(a.display,kD3DTextureAngle,reinterpret_cast<EGLClientBuffer>(texture),config,attributes):EGL_NO_SURFACE;
    D3D11_TEXTURE2D_DESC desc{};desc.Width=4;desc.Height=4;desc.MipLevels=1;desc.ArraySize=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count=1;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* staging=nullptr;if(texture)s.device->CreateTexture2D(&desc,nullptr,&staging);
    int first_row=-1;  // 1 red (GL's bottom row), 0 blue (its top row)
    if(pbuffer!=EGL_NO_SURFACE && staging && a.egl.makeCurrent(a.display,pbuffer,pbuffer,context)) {
        clear_color(0,0,1,1);clear(0x4000 /*GL_COLOR_BUFFER_BIT*/);
        enable(0x0C11 /*GL_SCISSOR_TEST*/);scissor(0,0,4,2);clear_color(1,0,0,1);clear(0x4000);disable(0x0C11);finish();
        s.context->CopyResource(staging,texture);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if(SUCCEEDED(s.context->Map(staging,0,D3D11_MAP_READ,0,&mapped))) {
            const auto* row=static_cast<const unsigned char*>(mapped.pData);
            first_row=row[0]==255 && row[2]==0?1:row[0]==0 && row[2]==255?0:-1;
            s.context->Unmap(staging,0);
        }
        a.egl.makeCurrent(a.display,current,current,context);
    }
    if(pbuffer!=EGL_NO_SURFACE)a.egl.destroySurface(a.display,pbuffer);
    if(staging)staging->Release();
    if(texture)texture->Release();
    if(first_row<0){s.reason=pbuffer==EGL_NO_SURFACE?"client-buffer-pbuffer-failed":"orientation-unknown";return;}
    s.bottom_up=first_row==1;s.usable=true;s.reason.clear();
}
// RenderThread, at the swap: the frame (in w.target) copied into a slot and
// queued to the window. 1 queued, 0 not shared (read back instead), -1 the
// window refused it.
int share_frame(Angle& a,WindowSurface& w,int64_t render_us,int64_t start) {
    auto& s=shared();
    Slot* slot=take_slot(s,w.width,w.height);if(!slot)return 0;
    a.flush();  // the frame's drawing reaches the device before the copy
    if(slot->mutex->AcquireSync(0,1000)!=S_OK){give_back(slot);return 0;}
    s.context->CopyResource(slot->texture,w.target);
    s.context->Flush();
    slot->mutex->ReleaseSync(0);
    auto* frame=new AndroDosGpuFrame;frame->share=slot->share;frame->slot=slot->id;frame->width=w.width;frame->height=w.height;
    frame->bottom_up=s.bottom_up;frame->recycle=recycle_frame;frame->owner=slot;
    return androdos_hwui::window_post_gpu(w.window,frame,w.width,w.height,render_us,start)?1:-1;  // the window took the reference
}
// The queue's buffer size: a new pbuffer when it changed (contents are new,
// as in a newly dequeued buffer of another size; HWUI then draws all of it).
void sync_size(Angle& a,WindowSurface& w) {
    if(lost())return;
    int width=0,height=0;
    if(!androdos_hwui::window_size(w.window,&width,&height) || (width==w.width && height==w.height))return;
    ID3D11Texture2D* target=nullptr;
    EGLSurface replacement=make_window_pbuffer(a,w,width,height,&target);
    if(replacement==EGL_NO_SURFACE){std::fprintf(stderr,"ANDRODOS_GPU_HWUI_RESIZE_ERROR=0x%x\n",a.egl.getError());return;}
    if(a.getCurrentSurface(EGL_DRAW)==w.pbuffer) {
        EGLContext context=a.getCurrentContext();
        if(!a.egl.makeCurrent(w.display,replacement,replacement,context)){a.egl.destroySurface(w.display,replacement);if(target)target->Release();return;}
    }
    a.egl.destroySurface(w.display,w.pbuffer);
    if(w.target)w.target->Release();
    w.pbuffer=replacement;w.target=target;w.width=width;w.height=height;
    std::fprintf(stderr,"ANDRODOS_GPU_HWUI_RESIZE=%d size=%dx%d\n",w.id,width,height);std::fflush(stderr);
}
// Diagnostics for the first frames of a surface: the GL bindings Skia's
// Ganesh tracks, at the start of a frame and at its swap.
void log_bindings(Angle& a,WindowSurface& w,const char* when) {
    if(w.swaps>=4)return;
    GLint vao=-1,element=-1,array=-1,program=-1,read=-1,draw=-1;
    a.getIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);a.getIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING,&element);
    a.getIntegerv(GL_ARRAY_BUFFER_BINDING,&array);a.getIntegerv(GL_CURRENT_PROGRAM,&program);
    a.getIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);a.getIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);
    std::fprintf(stderr,"ANDRODOS_GPU_HWUI_GL_STATE=%s surface=%d frame=%llu vao=%d element=%d array=%d program=%d read_fb=%d draw_fb=%d error=0x%x tid=%lu\n",
        when,w.id,static_cast<unsigned long long>(w.swaps+1),vao,element,array,program,read,draw,a.getError(),GetCurrentThreadId());
    std::fflush(stderr);
}
// The device is lost (reported once): the activity host draws in software
// from now on, and HWUI halts rendering on this surface (EGL_BAD_SURFACE).
// (Whichever of HWUI and the presenter finds the loss first reports it; the
// activity host and the presenter are told once, from here.)
std::atomic<bool> loss_handled{false};
EGLBoolean device_lost(Angle&,const char* signal) {
    mark_lost("hwui",signal);
    if(!loss_handled.exchange(true)){presenter_device_lost();androdos_hwui::notify_lost(signal);}
    set_error(EGL_BAD_SURFACE);return EGL_FALSE;
}
// The swap: the frame HWUI finished, read back from framebuffer 0 (rows
// bottom-up, RGBA) and queued to the window as top-down 32-bit BGRA.
EGLBoolean swap(Angle& a,WindowSurface& w) {
    const int64_t swap_entered=androdos_frame::now_ns();
    const FrameMarks frame=marks;marks=FrameMarks{};
    if(lost())return device_lost(a,"reported-by-presenter");
    if(a.getCurrentSurface(EGL_DRAW)!=w.pbuffer){set_error(EGL_BAD_SURFACE);return EGL_FALSE;}
    // Test only (ANDRODOS_GPU_TEST=device-lost): at the second swap the
    // context is lost as a GPU reset loses it, and so is the presenter's.
    static const bool lose_for_test=test_fault()==TestFault::DeviceLost;
    if(lose_for_test && total_swaps.load()==1) {
        const bool done=lose_current_context(a.egl);
        emit("ANDRODOS_GPU_TEST_LOSE=hwui %s\n",done?"context-lost":"unsupported");
        const char* signal=done?loss_signal(a.egl,a.display):nullptr;
        if(!signal)signal=done?"test-fault-unreported":"test-fault";
        mark_lost("hwui",signal);       // found here first ...
        presenter_lose_for_test();      // ... then the presenter's context goes too
        return device_lost(a,signal);
    }
    if(const char* signal=loss_signal(a.egl,a.display))return device_lost(a,signal);
    log_bindings(a,w,"swap");
    // Render time: from HWUI's start of the frame to the frame being queued.
    auto render_time=[&]{
        LARGE_INTEGER now{},frequency{};QueryPerformanceCounter(&now);QueryPerformanceFrequency(&frequency);
        const int64_t us=w.frame_start.QuadPart && frequency.QuadPart?(now.QuadPart-w.frame_start.QuadPart)*1000000/frequency.QuadPart:-1;
        w.frame_start.QuadPart=0;return us;
    };
    // A6: the frame starts when the UI thread began recording it (FrameInfo
    // DrawStart); a frame the RenderThread drew by itself (an animation)
    // starts at its sync.
    const bool recorded=frame.ui_start>0 && frame.ui_end>=frame.ui_start && frame.ui_end-frame.ui_start<INT64_C(60000000000);
    const int64_t start=recorded?frame.ui_start:frame.sync_start>0?frame.sync_start:swap_entered;
    // A6 shared frames: the frame goes to the window as a texture; read back
    // only when it cannot (no free slot, or the presenter cannot draw them).
    const bool sharing=w.target && shared().usable && presenter_takes_shared_frames.load();
    const int shared_result=sharing?share_frame(a,w,render_time(),start):0;
    if(shared_result<0){set_error(EGL_BAD_NATIVE_WINDOW);return EGL_FALSE;}
    int64_t readback_ns=-1;
    if(shared_result>0)frame_counts().shared.fetch_add(1);
    else {
    if(sharing)frame_counts().fallback.fetch_add(1);
    frame_counts().readback.fetch_add(1);
    const size_t count=static_cast<size_t>(w.width)*w.height;
    w.rgba.resize(count);w.bgra.resize(count);
    const int64_t readback_started=androdos_frame::now_ns();
    GLint framebuffer=0,alignment=4;a.getIntegerv(GL_FRAMEBUFFER_BINDING,&framebuffer);a.getIntegerv(GL_PACK_ALIGNMENT,&alignment);
    a.bindFramebuffer(GL_FRAMEBUFFER,0);a.pixelStorei(GL_PACK_ALIGNMENT,4);
    a.readPixels(0,0,w.width,w.height,GL_RGBA,GL_UNSIGNED_BYTE,w.rgba.data());
    const GLenum error=a.getError();
    a.pixelStorei(GL_PACK_ALIGNMENT,alignment);a.bindFramebuffer(GL_FRAMEBUFFER,static_cast<GLuint>(framebuffer));
    // Raw GL on HWUI's context: Ganesh's cached framebuffer and pixel-store
    // state is marked dirty, as HWUI does after a WebView functor's GL.
    if(auto* context=android::uirenderer::renderthread::CanvasContext::getActiveContext())
        if(auto* gr=context->getGrContext())gr->resetContext(kRenderTarget_GrGLBackendState|kPixelStore_GrGLBackendState);
    if(error!=GL_NO_ERROR) {
        if(const char* signal=loss_signal(a.egl,a.display))return device_lost(a,signal);
        if(error==0x0507 /*GL_CONTEXT_LOST*/)return device_lost(a,"gl-context-lost");
        std::fprintf(stderr,"ANDRODOS_GPU_HWUI_READBACK_ERROR=0x%x\n",error);set_error(EGL_BAD_SURFACE);return EGL_FALSE;
    }
    for(int row=0;row<w.height;++row) {
        const uint32_t* from=w.rgba.data()+static_cast<size_t>(w.height-1-row)*w.width;uint32_t* to=w.bgra.data()+static_cast<size_t>(row)*w.width;
        for(int col=0;col<w.width;++col){const uint32_t c=from[col];to[col]=(c&0xFF00FF00u)|((c&0xFF)<<16)|((c>>16)&0xFF);}
    }
    readback_ns=androdos_frame::now_ns()-readback_started;
    if(!androdos_hwui::window_post(w.window,w.bgra.data(),w.width,w.height,render_time(),start)){set_error(EGL_BAD_NATIVE_WINDOW);return EGL_FALSE;}
    }
    {
        using androdos_hwui::record_stage;
        if(recorded)record_stage(AndroDosStageUi,frame.ui_end-frame.ui_start);
        if(frame.sync_start>0 && frame.draw_start>=frame.sync_start)record_stage(AndroDosStageSync,frame.draw_start-frame.sync_start);
        if(frame.draw_start>0 && frame.flush>=frame.draw_start)record_stage(AndroDosStageDraw,frame.flush-frame.draw_start);
        if(frame.flush>0 && frame.swap>=frame.flush)record_stage(AndroDosStageFlush,frame.swap-frame.flush);
        if(readback_ns>=0)record_stage(AndroDosStageReadback,readback_ns);
        record_stage(AndroDosStageSwap,androdos_frame::now_ns()-(frame.swap>0?frame.swap:swap_entered));
    }
    ShaderCache::get().maybe_save();
    const uint64_t swaps=++w.swaps,total=total_swaps.fetch_add(1)+1;
    if(swaps==1 || total%25==0) {
        std::fprintf(stderr,"ANDRODOS_GPU_HWUI_SWAP=%llu surface=%d frame=%llu size=%dx%d tid=%lu thread=%s\n",static_cast<unsigned long long>(total),w.id,
            static_cast<unsigned long long>(swaps),w.width,w.height,GetCurrentThreadId(),androdos_hwui::on_render_thread()?"RenderThread":"other");
        std::fflush(stderr);
    }
    sync_size(a,w);
    set_error(EGL_SUCCESS);return EGL_TRUE;
}
}

extern "C" int AndroDosGpuPresenterStart();  // gpu_present.cpp
namespace androdos_hwui {
// The install check (main thread): the display, a context and a pbuffer of the
// configuration HWUI chooses, and the GL renderer behind them.
bool egl_check(std::string& identity) {
    auto* a=ready();if(!a)return false;
    const EGLint config_attributes[]={EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,
        EGL_SURFACE_TYPE,EGL_WINDOW_BIT|EGL_PBUFFER_BIT,EGL_NONE};
    EGLConfig config=nullptr;EGLint count=0;
    if(!a->egl.chooseConfig(a->display,config_attributes,&config,1,&count) || count!=1)return false;
    const EGLint context_attributes[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    EGLContext context=a->egl.createContext(a->display,config,EGL_NO_CONTEXT,context_attributes);if(context==EGL_NO_CONTEXT)return false;
    EGLSurface surface=make_pbuffer(*a,a->display,config,1,1);
    bool okay=surface!=EGL_NO_SURFACE && a->egl.makeCurrent(a->display,surface,surface,context);
    std::string renderer=okay?text(reinterpret_cast<const char*>(a->getString(GL_RENDERER))):"";
    // A6 shared frames: whether HWUI's frames can reach the presenter as textures.
    if(okay)check_shared(*a,config,context,surface);
    // The presenter starts now (else with the first window), so that HWUI's
    // first frame already knows whether it takes shared frames.
    if(shared().usable)AndroDosGpuPresenterStart();
    if(shared().usable)emit("ANDRODOS_GPU_FRAME_PATH=hwui-shared rows=%s",shared().bottom_up?"bottom-up":"top-down");
    else emit("ANDRODOS_GPU_FRAME_PATH=hwui-readback reason=%s",shared().reason.c_str());
    a->egl.makeCurrent(a->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    if(surface!=EGL_NO_SURFACE)a->egl.destroySurface(a->display,surface);
    a->egl.destroyContext(a->display,context);a->egl.releaseThread();
    identity=std::string(a->warp?"d3d11-warp|":"d3d11-hardware|")+a->adapter+"|"+renderer;
    return okay && !renderer.empty();
}
}

// The EGL 1.4 and extension entry points HWUI uses (C linkage, as declared by
// the original EGL headers).
extern "C" {
EGLint EGLAPIENTRY eglGetError(void) {
    if(own_error_set){own_error_set=false;const EGLint error=own_error;own_error=EGL_SUCCESS;if(auto* a=ready())a->egl.getError();return error;}
    auto* a=ready();return a?a->egl.getError():EGL_NOT_INITIALIZED;
}
EGLDisplay EGLAPIENTRY eglGetDisplay(EGLNativeDisplayType display) {
    auto* a=ready();if(!a || display!=EGL_DEFAULT_DISPLAY){set_error(EGL_BAD_PARAMETER);return EGL_NO_DISPLAY;}
    return a->display;
}
EGLBoolean EGLAPIENTRY eglInitialize(EGLDisplay dpy,EGLint* major,EGLint* minor){auto* a=ready();return a?a->egl.initialize(dpy,major,minor):EGL_FALSE;}
EGLBoolean EGLAPIENTRY eglTerminate(EGLDisplay dpy) {
    auto* a=ready();if(!a)return EGL_FALSE;
    // A6 shared frames: the display's device goes with it (a display
    // initialized again has another): later frames are read back. HWUI
    // terminates its display only when it releases its rendering context
    // (TRIM_MEMORY_COMPLETE, the end of the process).
    if(dpy==a->display){std::lock_guard<std::mutex> hold(shared().lock);shared().usable=false;}
    const EGLBoolean result=a->egl.terminate(dpy);
    if(dpy==a->display)androdos_hwui::display_terminated();
    return result;
}
const char* EGLAPIENTRY eglQueryString(EGLDisplay dpy,EGLint name) {
    auto* a=ready();if(!a)return nullptr;
    if(dpy==a->display && name==EGL_EXTENSIONS)return a->extensions.c_str();
    return a->egl.queryString(dpy,name);
}
EGLBoolean EGLAPIENTRY eglChooseConfig(EGLDisplay dpy,const EGLint* attrib_list,EGLConfig* configs,EGLint config_size,EGLint* num_config) {
    auto* a=ready();if(!a)return EGL_FALSE;
    // Window surfaces are pbuffers: every configuration must make them.
    std::vector<EGLint> attributes;
    for(const EGLint* p=attrib_list;p && *p!=EGL_NONE;p+=2){attributes.push_back(p[0]);attributes.push_back(p[0]==EGL_SURFACE_TYPE?(p[1]|EGL_PBUFFER_BIT):p[1]);}
    attributes.push_back(EGL_NONE);
    return a->egl.chooseConfig(dpy,attributes.data(),configs,config_size,num_config);
}
EGLBoolean EGLAPIENTRY eglGetConfigAttrib(EGLDisplay dpy,EGLConfig config,EGLint attribute,EGLint* value){auto* a=ready();return a?a->getConfigAttrib(dpy,config,attribute,value):EGL_FALSE;}
EGLSurface EGLAPIENTRY eglCreateWindowSurface(EGLDisplay dpy,EGLConfig config,EGLNativeWindowType win,const EGLint*) {
    auto* a=ready();if(!a)return EGL_NO_SURFACE;
    if(lost()){set_error(EGL_BAD_ALLOC);return EGL_NO_SURFACE;}
    auto* window=static_cast<ANativeWindow*>(win);int width=0,height=0;
    if(!androdos_hwui::is_window(window) || !androdos_hwui::window_size(window,&width,&height)){set_error(EGL_BAD_NATIVE_WINDOW);return EGL_NO_SURFACE;}
    auto* w=new WindowSurface;w->display=dpy;w->config=config;w->window=window;w->width=width;w->height=height;w->id=next_surface.fetch_add(1);
    w->pbuffer=make_window_pbuffer(*a,*w,width,height,&w->target);
    if(w->pbuffer==EGL_NO_SURFACE){delete w;return EGL_NO_SURFACE;}
    window->incStrong(nullptr);
    {std::lock_guard<std::mutex> hold(surfaces_lock);surfaces.insert(w);}
    std::fprintf(stderr,"ANDRODOS_GPU_HWUI_SURFACE=%d size=%dx%d\n",w->id,width,height);std::fflush(stderr);
    return w;
}
EGLSurface EGLAPIENTRY eglCreatePbufferSurface(EGLDisplay dpy,EGLConfig config,const EGLint* attrib_list){auto* a=ready();return a?a->egl.createPbufferSurface(dpy,config,attrib_list):EGL_NO_SURFACE;}
EGLBoolean EGLAPIENTRY eglDestroySurface(EGLDisplay dpy,EGLSurface surface) {
    auto* a=ready();if(!a)return EGL_FALSE;
    if(auto* w=window_surface(surface)) {
        {std::lock_guard<std::mutex> hold(surfaces_lock);surfaces.erase(w);}
        const EGLBoolean result=a->egl.destroySurface(dpy,w->pbuffer);
        if(w->target)w->target->Release();
        w->window->decStrong(nullptr);w->magic=0;delete w;return result;
    }
    return a->egl.destroySurface(dpy,surface);
}
EGLBoolean EGLAPIENTRY eglQuerySurface(EGLDisplay dpy,EGLSurface surface,EGLint attribute,EGLint* value) {
    auto* a=ready();if(!a)return EGL_FALSE;
    if(auto* w=window_surface(surface)) {
        // Before a frame (HWUI's beginFrame asks for the width first): the
        // size of the buffer the next frame is drawn into.
        if(attribute==EGL_WIDTH) {
            sync_size(*a,*w);
            if(a->getCurrentSurface(EGL_DRAW)==w->pbuffer){log_bindings(*a,*w,"begin");QueryPerformanceCounter(&w->frame_start);}
        }
        return a->egl.querySurface(dpy,w->pbuffer,attribute,value);
    }
    return a->egl.querySurface(dpy,surface,attribute,value);
}
EGLBoolean EGLAPIENTRY eglSurfaceAttrib(EGLDisplay dpy,EGLSurface surface,EGLint attribute,EGLint value) {
    auto* a=ready();if(!a)return EGL_FALSE;
    // A window surface keeps its contents between frames (one pbuffer), which
    // satisfies both swap behaviours HWUI asks for.
    if(window_surface(surface) && attribute==EGL_SWAP_BEHAVIOR && (value==EGL_BUFFER_PRESERVED || value==EGL_BUFFER_DESTROYED)){set_error(EGL_SUCCESS);return EGL_TRUE;}
    return a->surfaceAttrib(dpy,angle_surface(surface),attribute,value);
}
EGLBoolean EGLAPIENTRY eglReleaseThread(void){auto* a=ready();return a?a->egl.releaseThread():EGL_TRUE;}
EGLBoolean EGLAPIENTRY eglSwapInterval(EGLDisplay dpy,EGLint interval){auto* a=ready();return a?a->egl.swapInterval(dpy,interval):EGL_FALSE;}
EGLContext EGLAPIENTRY eglCreateContext(EGLDisplay dpy,EGLConfig config,EGLContext share,const EGLint* attrib_list) {
    auto* a=ready();if(!a)return EGL_NO_CONTEXT;
    // A request for OpenGL ES 2 gets ES 3, which is backward compatible with
    // it (EGL_KHR_create_context allows it, and Android's drivers do it):
    // HWUI asks for 2, and Skia's Ganesh runs ES 3 paths on ANGLE (an ES 2
    // context faulted in ANGLE's indexed draws of glyph quads).
    std::vector<EGLint> attributes;bool upgraded=false,reset=false;
    for(const EGLint* p=attrib_list;p && *p!=EGL_NONE;p+=2) {
        const bool version=p[0]==EGL_CONTEXT_CLIENT_VERSION && p[1]==2;
        attributes.push_back(p[0]);attributes.push_back(version?3:p[1]);upgraded|=version;reset|=p[0]==kResetNotificationStrategy;
    }
    // A robust context: a lost device is reported (glGetGraphicsResetStatusEXT).
    const bool robust=a->robust && !reset && dpy==a->display;
    if(robust){attributes.push_back(kResetNotificationStrategy);attributes.push_back(kLoseContextOnReset);}
    attributes.push_back(EGL_NONE);
    EGLContext context=a->egl.createContext(dpy,config,share,attributes.data());
    if(context==EGL_NO_CONTEXT && robust) {
        attributes.resize(attributes.size()-3);attributes.push_back(EGL_NONE);
        context=a->egl.createContext(dpy,config,share,attributes.data());
    }
    if(context==EGL_NO_CONTEXT && upgraded)context=a->egl.createContext(dpy,config,share,attrib_list);
    std::fprintf(stderr,"ANDRODOS_GPU_HWUI_CONTEXT=%s%s\n",context==EGL_NO_CONTEXT?"failed":upgraded?"es3-for-es2":"as-requested",robust?" robust":"");std::fflush(stderr);
    return context;
}
EGLBoolean EGLAPIENTRY eglDestroyContext(EGLDisplay dpy,EGLContext ctx){auto* a=ready();return a?a->egl.destroyContext(dpy,ctx):EGL_FALSE;}
EGLBoolean EGLAPIENTRY eglMakeCurrent(EGLDisplay dpy,EGLSurface draw,EGLSurface read,EGLContext ctx) {
    auto* a=ready();if(!a)return EGL_FALSE;
    // After a device loss HWUI's EglManager still makes its surfaces current
    // (and aborts if that fails): it succeeds, and nothing is drawn.
    if(lost() && ctx!=EGL_NO_CONTEXT){a->egl.makeCurrent(dpy,angle_surface(draw),angle_surface(read),ctx);set_error(EGL_SUCCESS);return EGL_TRUE;}
    return a->egl.makeCurrent(dpy,angle_surface(draw),angle_surface(read),ctx);
}
EGLContext EGLAPIENTRY eglGetCurrentContext(void){auto* a=ready();return a?a->getCurrentContext():EGL_NO_CONTEXT;}
EGLDisplay EGLAPIENTRY eglGetCurrentDisplay(void){auto* a=ready();return a?a->getCurrentDisplay():EGL_NO_DISPLAY;}
EGLBoolean EGLAPIENTRY eglQueryContext(EGLDisplay dpy,EGLContext ctx,EGLint attribute,EGLint* value){auto* a=ready();return a?a->queryContext(dpy,ctx,attribute,value):EGL_FALSE;}
EGLBoolean EGLAPIENTRY eglSwapBuffers(EGLDisplay dpy,EGLSurface surface) {
    auto* a=ready();if(!a)return EGL_FALSE;
    if(auto* w=window_surface(surface))return swap(*a,*w);
    return a->egl.swapBuffers(dpy,surface);
}
EGLBoolean EGLAPIENTRY eglSwapBuffersWithDamageKHR(EGLDisplay dpy,EGLSurface surface,const EGLint*,EGLint) {
    // The whole frame is queued; the damage rectangles are only a hint.
    return eglSwapBuffers(dpy,surface);
}
__eglMustCastToProperFunctionPointerType EGLAPIENTRY eglGetProcAddress(const char* name) {
    auto* a=ready();if(!a || !name)return nullptr;
    // A6 shader time: the compile and link calls Skia makes are timed (gpu_egl.h).
    if(auto proc=a->egl.getProcAddress(name))return timed_gl::wrap(name,proc);
    return timed_gl::wrap(name,reinterpret_cast<__eglMustCastToProperFunctionPointerType>(GetProcAddress(a->egl.gles,name)));
}
// EGL_KHR_fence_sync / EGL_KHR_wait_sync when ANGLE offers them.
EGLSyncKHR EGLAPIENTRY eglCreateSyncKHR(EGLDisplay dpy,EGLenum type,const EGLint* attrib_list) {
    auto* a=ready();if(!a || !a->createSync){set_error(EGL_BAD_DISPLAY);return EGL_NO_SYNC_KHR;}
    return a->createSync(dpy,type,attrib_list);
}
EGLBoolean EGLAPIENTRY eglDestroySyncKHR(EGLDisplay dpy,EGLSyncKHR sync) {
    auto* a=ready();if(!a || !a->destroySync){set_error(EGL_BAD_DISPLAY);return EGL_FALSE;}
    return a->destroySync(dpy,sync);
}
EGLint EGLAPIENTRY eglClientWaitSyncKHR(EGLDisplay dpy,EGLSyncKHR sync,EGLint flags,EGLTimeKHR timeout) {
    auto* a=ready();if(!a || !a->clientWaitSync){set_error(EGL_BAD_DISPLAY);return EGL_FALSE;}
    return a->clientWaitSync(dpy,sync,flags,timeout);
}
EGLint EGLAPIENTRY eglWaitSyncKHR(EGLDisplay dpy,EGLSyncKHR sync,EGLint flags) {
    auto* a=ready();if(!a || !a->waitSync){set_error(EGL_BAD_DISPLAY);return EGL_FALSE;}
    return a->waitSync(dpy,sync,flags);
}
// Not offered (EGL_KHR_partial_update, EGL_ANDROID_native_fence_sync): HWUI
// only reaches them when the extension is listed.
EGLBoolean EGLAPIENTRY eglSetDamageRegionKHR(EGLDisplay,EGLSurface,EGLint*,EGLint){set_error(EGL_BAD_ACCESS);return EGL_FALSE;}
EGLint EGLAPIENTRY eglDupNativeFenceFDANDROID(EGLDisplay,EGLSyncKHR){set_error(EGL_BAD_PARAMETER);return EGL_NO_NATIVE_FENCE_FD_ANDROID;}

// GLES entry points HWUI calls itself (Skia's come from eglGetProcAddress).
void GL_APIENTRY glBindFramebuffer(GLenum target,GLuint framebuffer){angle().bindFramebuffer(target,framebuffer);}
GLenum GL_APIENTRY glCheckFramebufferStatus(GLenum target){return angle().checkFramebufferStatus(target);}
void GL_APIENTRY glDrawBuffers(GLsizei n,const GLenum* bufs){angle().drawBuffers(n,bufs);}
void GL_APIENTRY glFlush(void){angle().flush();}
GLenum GL_APIENTRY glGetError(void){return angle().getError();}
void GL_APIENTRY glGetIntegerv(GLenum pname,GLint* data){angle().getIntegerv(pname,data);}
const GLubyte* GL_APIENTRY glGetString(GLenum name){return angle().getString(name);}
void GL_APIENTRY glReadBuffer(GLenum src){angle().readBuffer(src);}
}
// A6 frame stages: HWUI's GL pipeline marks its flush and its swap
// (windows-hwui-gpu.patch, SkiaOpenGLPipeline.cpp), on the RenderThread.
void AndroDosHwuiFlushStart(){marks.flush=androdos_frame::now_ns();}
void AndroDosHwuiSwapStart(const android::uirenderer::FrameInfo* info) {
    using android::uirenderer::FrameInfoIndex;
    marks.swap=androdos_frame::now_ns();
    if(!info)return;
    marks.ui_start=info->get(FrameInfoIndex::DrawStart);marks.ui_end=info->get(FrameInfoIndex::SyncQueued);
    marks.sync_start=info->get(FrameInfoIndex::SyncStart);marks.draw_start=info->get(FrameInfoIndex::IssueDrawCommandsStart);
}
// Android's libEGL marks the start of a frame for systrace (declared by HWUI's
// EglManager.cpp); there is no systrace here.
void EGLAPIENTRY eglBeginFrame(EGLDisplay,EGLSurface){}
// A6 shader cache: libEGL's egl_cache file, named by HardwareRenderer.setupDiskCache
// (windows-hardware-renderer-jni.patch).
namespace android {
void egl_set_cache_filename(const char* filename){if(filename)androdos_gpu::ShaderCache::get().set_file(filename);}
}
