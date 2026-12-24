// SPDX-License-Identifier: Apache-2.0
// A5 window presenter (art/framework/GPU-HOST.md): when this process draws
// on the GPU (gpu_select.h: automatic selection or ANDRODOS_GPU), each
// window the compositor creates gets an EGLSurface over its HWND, and its
// frames reach the desktop through ANGLE's Direct3D 11 swap chain instead of
// GDI, the way SurfaceFlinger's RenderEngine composes with Skia on GL.
//
// Threads: the compositor's window thread owns the HWNDs; one presenter
// thread owns EGL (display, context, every window surface) and Skia's
// GrDirectContext, as HWUI's RenderThread owns them. The window thread only
// queues work: creation and presents are asynchronous, frames are copied when
// queued. Destruction waits for the presenter to release the surface before
// the HWND goes, and while it waits it handles messages sent to the window
// thread (DXGI may send its window messages), so neither thread can block the
// other. The presenter never sends a message to a window. A window that changed
// its size waits the same way for its first present, for a moment at most
// (AndroDosGpuWindowWait).
//
// A6 shared frames (gpu_frame.h): HWUI's frames arrive as textures shared
// with this display's device; a window's present is a list of layers (its
// frame, then its child windows, each a shared frame or pixels), composited
// here as the compositor composites on the CPU. Nothing is read back to the
// CPU on the way to the screen: the swap chain only while readWindow asks
// (AndroDosGpuWindowWantReadback), a shared frame only when a CPU reader asks
// (AndroDosGpuFrameRead, a copy into a staging texture of this device). The
// swap does not wait for the vertical blank (interval 0): the desktop shows
// the last frame presented at its next composition.
//
// Device loss (A5 milestone 3): when a present finds its context lost (GL
// reset status, Direct3D removed device), the presenter releases every
// window surface, stops presenting and asks each window to repaint; the
// compositor then paints them with GDI (AndroDosGpuPresenterLost), as on the
// CPU path, and new windows get no surface.
#include "gpu_egl.h"
#include "gpu_frame.h"
#include "frame_clock.h"
#include "framework_gpu.h"
#include "picture_fit.h"
#include "shader_cache.h"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <list>
#include <memory>
#include <mutex>
#include <new>
#include <vector>
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkRect.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLAssembleInterface.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLDirectContext.h"

bool AndroDosResourceIsContained();
namespace {
using namespace androdos_gpu;
// One layer of a present: a shared frame (a reference held) or pixels.
struct Layer {
    std::shared_ptr<AndroDosGpuFrame> frame;std::vector<uint32_t> pixels;
    int width=0,height=0,x=0,y=0;bool dim=false;float amount=0;
    // A window's own layers (AndroDosGpuLayer): scaled, clipped, translucent, or a colour.
    float dst_left=0,dst_top=0,dst_width=0,dst_height=0;
    bool clip=false;float clip_left=0,clip_top=0,clip_right=0,clip_bottom=0;
    float alpha=1;bool has_color=false;uint32_t color=0;
};
std::shared_ptr<AndroDosGpuFrame> hold_frame(AndroDosGpuFrame* frame) {
    if(!frame)return nullptr;
    frame_retain(frame);return std::shared_ptr<AndroDosGpuFrame>(frame,[](AndroDosGpuFrame* f){frame_release(f);});
}
}
struct AndroDosGpuWindow {
    HWND window=nullptr;
    EGLSurface surface=EGL_NO_SURFACE;bool interval_set=false;
    bool failed=false;
    std::vector<Layer> layers;int canvas_width=0,canvas_height=0;  // the last present (presenter thread only)
    std::atomic<uint64_t> presented{0};int presented_width=0,presented_height=0;  // presenter thread only
    androdos_fit::Size fitted,fitted_in;  // the last fit logged (presenter thread only)
    // A6: readWindow asks for the swap chain's pixels (tests); none otherwise.
    std::atomic<int> want_readback{0};
    // What the GPU drew into the window surface's back buffer for the last
    // present read back (before the swap), top-down 32-bit BGRA, for readWindow.
    std::mutex readback_lock;std::vector<uint32_t> readback;int readback_width=0,readback_height=0;
};
namespace {
struct Task {
    enum Kind{Create,Present,Repaint,Destroy,Lose,Lost,Read,Wait} kind;
    AndroDosGpuWindow* window=nullptr;
    std::vector<Layer> layers;int width=0,height=0;  // Present: the layers and the canvas size
    HANDLE done=nullptr;
    // A6 frame stages: when it was queued, and the frame's start (0: a
    // repaint or an untimed present, which records no stage).
    int64_t queued_ns=0,frame_start_ns=0;
    // Read: a shared frame's pixels into out (top-down BGRA); *result 1 if read.
    AndroDosGpuFrame* frame=nullptr;uint32_t* out=nullptr;int* result=nullptr;
    // Wait: set when its turn comes; whoever waited may have gone (the last one closes it).
    std::shared_ptr<void> reached;
};
std::atomic<AndroDosStageSink> stage_sink{nullptr};
void stage(int which,int64_t ns){if(auto sink=stage_sink.load())sink(which,ns);}
constexpr EGLenum kD3DTextureAngle=0x33A3;  // EGL_D3D_TEXTURE_ANGLE (EGL_ANGLE_d3d_texture_client_buffer)
constexpr GUID kIidTexture2D={0x6f15aaf2,0xd208,0x4e89,{0x9a,0xb4,0x48,0x95,0x35,0xd3,0x4f,0x9c}};
constexpr GUID kIidKeyedMutex={0x9d8e1289,0xd7b3,0x465f,{0x81,0x26,0x25,0x0e,0x34,0x9a,0xf8,0x5d}};
// A shared slot opened on this display's device: for reading (the texture)
// and for drawing (a pbuffer over it bound to a GL texture).
struct Opened{uint64_t slot=0;ID3D11Texture2D* texture=nullptr;IDXGIKeyedMutex* mutex=nullptr;EGLSurface pbuffer=EGL_NO_SURFACE;unsigned gl_texture=0;uint64_t used=0;};
struct Presenter {
    std::mutex lock;std::condition_variable wake;std::deque<Task> tasks;bool quit=false;
    HANDLE thread=nullptr;HANDLE ready=nullptr;bool started=false,usable=false;
    Egl egl;EGLDisplay display=EGL_NO_DISPLAY;EGLConfig config=nullptr;EGLContext context=EGL_NO_CONTEXT;EGLSurface idle=EGL_NO_SURFACE;
    EGLSurface current=EGL_NO_SURFACE;  // the surface made current last (presenter thread)
    sk_sp<GrDirectContext> gr;
    std::vector<AndroDosGpuWindow*> windows;  // with a surface request (presenter thread)
    std::atomic<bool> lost{false};
    int64_t display_ns=0;  // A6: the presenter's display, context and Skia start
    // A6 shared frames (presenter thread).
    bool shared=false;std::string shared_reason;EGLConfig bind_config=nullptr;
    ID3D11Device* device=nullptr;ID3D11DeviceContext* d3d=nullptr;
    using FromClientBuffer=EGLSurface (EGLAPIENTRY*)(EGLDisplay,EGLenum,EGLClientBuffer,EGLConfig,const EGLint*);
    using TexImage=EGLBoolean (EGLAPIENTRY*)(EGLDisplay,EGLSurface,EGLint);
    FromClientBuffer from_client_buffer=nullptr;TexImage bind_tex_image=nullptr,release_tex_image=nullptr;
    // A list: present() keeps the Opened* of each layer while it opens the
    // next layer's slot. A vector moved its elements when that opening grew
    // it, and the pointers kept went stale (Material Files' GPU run, two
    // shared frames in one window, ended in present() reading address 0).
    std::list<Opened> opened;uint64_t uses=0;
    ID3D11Texture2D* staging=nullptr;int staging_width=0,staging_height=0;
};
Presenter& presenter(){static Presenter* instance=new Presenter;return *instance;}  // process lifetime
bool make_current(Presenter& p,EGLSurface surface) {
    if(p.current==surface)return true;
    if(!p.egl.makeCurrent(p.display,surface,surface,p.context)){p.current=EGL_NO_SURFACE;return false;}
    p.current=surface;return true;
}
// A6 shared frames: whether this display can open HWUI's slots and draw them.
void check_shared(Presenter& p) {
    const char* extensions=p.egl.queryString(p.display,EGL_EXTENSIONS);
    EGLAttrib device=0,d3d=0;
    if(p.egl.queryDisplayAttrib(p.display,kDeviceExt,&device) && device && p.egl.queryDeviceAttrib(reinterpret_cast<EGLDeviceEXT>(device),kD3D11DeviceAngle,&d3d) && d3d) {
        p.device=reinterpret_cast<ID3D11Device*>(d3d);p.device->GetImmediateContext(&p.d3d);
    }
    p.from_client_buffer=reinterpret_cast<Presenter::FromClientBuffer>(GetProcAddress(p.egl.egl,"eglCreatePbufferFromClientBuffer"));
    p.bind_tex_image=reinterpret_cast<Presenter::TexImage>(GetProcAddress(p.egl.egl,"eglBindTexImage"));
    p.release_tex_image=reinterpret_cast<Presenter::TexImage>(GetProcAddress(p.egl.egl,"eglReleaseTexImage"));
    const EGLint bind_attributes[]={EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_BIND_TO_TEXTURE_RGBA,EGL_TRUE,
        EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_NONE};
    EGLint configs=0;
    if(!has_extension(extensions,"EGL_ANGLE_d3d_texture_client_buffer"))p.shared_reason="no-client-buffer-extension";
    else if(!p.device || !p.d3d)p.shared_reason="no-d3d11-device";
    else if(!p.from_client_buffer || !p.bind_tex_image || !p.release_tex_image)p.shared_reason="no-client-buffer-entry";
    else if(!p.egl.chooseConfig(p.display,bind_attributes,&p.bind_config,1,&configs) || configs!=1)p.shared_reason="no-bind-to-texture-config";
    else p.shared=true;
}
bool initialize(Presenter& p) {
    if(!gpu_selected() || lost())return false;
    if(!AndroDosResourceIsContained() || !load_egl(p.egl))return false;
    bool warp=false;p.display=open_display(p.egl,selected(),warp);if(p.display==EGL_NO_DISPLAY)return false;
    // A6 shader cache: Android's EGL blob cache for this display too.
    ShaderCache::get().set_file_from_app_id();
    ShaderCache::get().attach(p.display,p.egl.queryString(p.display,EGL_EXTENSIONS),p.egl.getProcAddress("eglSetBlobCacheFuncsANDROID"));
    const EGLint config_attributes[]={EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,
        EGL_SURFACE_TYPE,EGL_WINDOW_BIT|EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_NONE};
    EGLint configs=0;if(!p.egl.chooseConfig(p.display,config_attributes,&p.config,1,&configs) || configs!=1)return false;
    // A robust context reports a lost device (reset status).
    const EGLint robust_attributes[]={EGL_CONTEXT_CLIENT_VERSION,3,kResetNotificationStrategy,kLoseContextOnReset,EGL_NONE};
    const EGLint context_attributes[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    if(has_extension(p.egl.queryString(p.display,EGL_EXTENSIONS),"EGL_EXT_create_context_robustness"))
        p.context=p.egl.createContext(p.display,p.config,EGL_NO_CONTEXT,robust_attributes);
    if(p.context==EGL_NO_CONTEXT)p.context=p.egl.createContext(p.display,p.config,EGL_NO_CONTEXT,context_attributes);
    if(p.context==EGL_NO_CONTEXT)return false;
    const EGLint idle_attributes[]={EGL_WIDTH,1,EGL_HEIGHT,1,EGL_NONE};
    p.idle=p.egl.createPbufferSurface(p.display,p.config,idle_attributes);
    if(p.idle==EGL_NO_SURFACE || !make_current(p,p.idle))return false;
    auto gl=GrGLMakeAssembledInterface(&p.egl,gl_proc);if(!gl)return false;
    p.gr=GrDirectContexts::MakeGL(gl);if(!p.gr)return false;
    std::fprintf(stderr,"ANDRODOS_GPU_PRESENTER=%s|%s\n",warp?"d3d11-warp":"d3d11-hardware",adapter_of(p.egl,p.display).c_str());std::fflush(stderr);
    check_shared(p);
    if(p.shared)emit("ANDRODOS_GPU_FRAME_PATH=presenter-shared");
    else emit("ANDRODOS_GPU_FRAME_PATH=presenter-pixels reason=%s",p.shared_reason.c_str());
    presenter_takes_shared_frames.store(p.shared?1:0);
    return true;
}
// The device is lost: every window surface is released and each window
// repaints itself (the compositor paints lost windows with GDI).
void release_all(Presenter& p,const char* signal) {
    if(p.lost.exchange(true))return;
    mark_lost("presenter",signal);
    presenter_takes_shared_frames.store(0);
    p.egl.makeCurrent(p.display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);p.current=EGL_NO_SURFACE;
    for(auto* w:p.windows) {
        if(w->surface!=EGL_NO_SURFACE){p.egl.destroySurface(p.display,w->surface);w->surface=EGL_NO_SURFACE;}
        w->failed=true;
        InvalidateRect(w->window,nullptr,FALSE);  // posts WM_PAINT; sends nothing
    }
    emit("ANDRODOS_GPU_PRESENTER_LOST=windows-released %zu signal=%s\n",p.windows.size(),signal);
}
// After an EGL or Skia call on a window: a lost device releases everything.
bool check_lost(Presenter& p) {
    if(const char* signal=loss_signal(p.egl,p.display)){release_all(p,signal);return true;}
    return false;
}
using GenTextures=void (*)(int,unsigned*);using BindTexture=void (*)(unsigned,unsigned);using DeleteTextures=void (*)(int,const unsigned*);
void close_opened(Presenter& p,Opened& o) {
    if(o.gl_texture) {
        static const auto remove=reinterpret_cast<DeleteTextures>(gl_proc(&p.egl,"glDeleteTextures"));
        p.release_tex_image(p.display,o.pbuffer,EGL_BACK_BUFFER);remove(1,&o.gl_texture);o.gl_texture=0;
    }
    if(o.pbuffer!=EGL_NO_SURFACE){p.egl.destroySurface(p.display,o.pbuffer);o.pbuffer=EGL_NO_SURFACE;}
    if(o.mutex){o.mutex->Release();o.mutex=nullptr;}
    if(o.texture){o.texture->Release();o.texture=nullptr;}
}
// A shared frame's slot opened on this device (kept for the next frames in
// it; the least used go beyond 12). gl: also bound to a GL texture (a
// context of this display current).
Opened* open(Presenter& p,const AndroDosGpuFrame& frame,bool gl) {
    if(!p.device || !frame.share)return nullptr;
    Opened* found=nullptr;
    for(auto& o:p.opened)if(o.slot==frame.slot){found=&o;break;}
    if(!found) {
        if(p.opened.size()>=12) {
            auto oldest=std::min_element(p.opened.begin(),p.opened.end(),[](const Opened& a,const Opened& b){return a.used<b.used;});
            close_opened(p,*oldest);p.opened.erase(oldest);
        }
        Opened o;o.slot=frame.slot;
        if(FAILED(p.device->OpenSharedResource(frame.share,kIidTexture2D,reinterpret_cast<void**>(&o.texture))) || !o.texture)return nullptr;
        if(FAILED(o.texture->QueryInterface(kIidKeyedMutex,reinterpret_cast<void**>(&o.mutex))) || !o.mutex){o.texture->Release();return nullptr;}
        p.opened.push_back(o);found=&p.opened.back();
    }
    found->used=++p.uses;
    if(gl && !found->gl_texture) {
        if(!p.shared)return nullptr;
        const EGLint attributes[]={EGL_TEXTURE_FORMAT,EGL_TEXTURE_RGBA,EGL_TEXTURE_TARGET,EGL_TEXTURE_2D,EGL_NONE};
        if(found->pbuffer==EGL_NO_SURFACE)found->pbuffer=p.from_client_buffer(p.display,kD3DTextureAngle,reinterpret_cast<EGLClientBuffer>(found->texture),p.bind_config,attributes);
        if(found->pbuffer==EGL_NO_SURFACE) {
            static std::atomic<bool> reported{false};
            if(!reported.exchange(true))emit("ANDRODOS_GPU_FRAME_PATH_ERROR=presenter-client-buffer 0x%x",static_cast<unsigned>(p.egl.getError()));
            return nullptr;
        }
        static const auto generate=reinterpret_cast<GenTextures>(gl_proc(&p.egl,"glGenTextures"));
        static const auto bind=reinterpret_cast<BindTexture>(gl_proc(&p.egl,"glBindTexture"));
        unsigned id=0;generate(1,&id);bind(0x0DE1 /*GL_TEXTURE_2D*/,id);
        const bool bound=p.bind_tex_image(p.display,found->pbuffer,EGL_BACK_BUFFER)==EGL_TRUE;
        bind(0x0DE1,0);
        if(!bound) {
            static const auto remove=reinterpret_cast<DeleteTextures>(gl_proc(&p.egl,"glDeleteTextures"));
            remove(1,&id);
            static std::atomic<bool> reported{false};
            if(!reported.exchange(true))emit("ANDRODOS_GPU_FRAME_PATH_ERROR=presenter-bind-tex-image 0x%x",static_cast<unsigned>(p.egl.getError()));
            return nullptr;
        }
        found->gl_texture=id;
    }
    return found;
}
// A shared frame's pixels (top-down BGRA), through a staging texture of this
// device: the slot is copied on the GPU, then mapped.
bool read_frame(Presenter& p,const AndroDosGpuFrame& frame,uint32_t* out) {
    Opened* o=open(p,frame,false);if(!o || !p.d3d)return false;
    if(!p.staging || p.staging_width!=frame.width || p.staging_height!=frame.height) {
        if(p.staging){p.staging->Release();p.staging=nullptr;}
        D3D11_TEXTURE2D_DESC desc{};desc.Width=static_cast<UINT>(frame.width);desc.Height=static_cast<UINT>(frame.height);desc.MipLevels=1;desc.ArraySize=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.SampleDesc.Count=1;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if(FAILED(p.device->CreateTexture2D(&desc,nullptr,&p.staging)) || !p.staging){p.staging=nullptr;return false;}
        p.staging_width=frame.width;p.staging_height=frame.height;
    }
    if(o->mutex->AcquireSync(0,2000)!=S_OK)return false;
    p.d3d->CopyResource(p.staging,o->texture);
    o->mutex->ReleaseSync(0);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if(FAILED(p.d3d->Map(p.staging,0,D3D11_MAP_READ,0,&mapped)))return false;
    for(int row=0;row<frame.height;++row) {
        const auto* from=reinterpret_cast<const uint32_t*>(static_cast<const unsigned char*>(mapped.pData)+static_cast<size_t>(frame.bottom_up?frame.height-1-row:row)*mapped.RowPitch);
        uint32_t* to=out+static_cast<size_t>(row)*frame.width;
        for(int col=0;col<frame.width;++col){const uint32_t c=from[col];to[col]=(c&0xFF00FF00u)|((c&0xFF)<<16)|((c>>16)&0xFF);}  // RGBA to BGRA
    }
    p.d3d->Unmap(p.staging,0);
    return true;
}
// Composites the window's layers into the default framebuffer of its window
// surface (top-left aligned on a white canvas, as in the GDI path) and swaps.
// A canvas of another size than the client area (the app has not drawn for a
// new size yet, or Windows changed it while this was drawn) is fitted into it:
// the swap chain's own scaling, and the desktop's, stretch it.
// A6 frame stages: timed (the frame's first present) records the presenter's
// stages for it.
bool present(Presenter& p,AndroDosGpuWindow& w,const Task* timed=nullptr) {
    const int64_t started=androdos_frame::now_ns();
    if(p.lost.load() || w.failed || w.surface==EGL_NO_SURFACE || w.layers.empty())return false;
    if(!make_current(p,w.surface)){if(!check_lost(p))w.failed=true;return false;}
    if(check_lost(p))return false;
    EGLint width=0,height=0;
    for(int attempt=0;;++attempt) {
        p.egl.querySurface(p.display,w.surface,EGL_WIDTH,&width);p.egl.querySurface(p.display,w.surface,EGL_HEIGHT,&height);
        // The swap chain keeps the client size it was made with until a swap
        // notices the change (and that swap is stretched): a window whose client
        // area changed gets a new surface first. GetClientRect sends no message.
        RECT client{};
        if(GetClientRect(w.window,&client) && client.right>0 && client.bottom>0 && (client.right!=width || client.bottom!=height)) {
            make_current(p,p.idle);
            p.egl.destroySurface(p.display,w.surface);w.interval_set=false;
            const EGLint attributes[]={EGL_NONE};
            w.surface=p.egl.createWindowSurface(p.display,p.config,reinterpret_cast<EGLNativeWindowType>(w.window),attributes);
            if(w.surface==EGL_NO_SURFACE || !make_current(p,w.surface)){if(!check_lost(p))w.failed=true;return false;}
            p.egl.querySurface(p.display,w.surface,EGL_WIDTH,&width);p.egl.querySurface(p.display,w.surface,EGL_HEIGHT,&height);
        }
        if(width<=0 || height<=0)return false;
        // A6: the swap returns without waiting for the vertical blank; the desktop
        // composes the last frame presented.
        if(!w.interval_set){p.egl.swapInterval(p.display,0);w.interval_set=true;}
        // Shared frames opened (and bound to GL textures) before Skia's state is reset.
        std::vector<Opened*> textures(w.layers.size(),nullptr);
        for(size_t i=0;i<w.layers.size();++i)if(w.layers[i].frame)textures[i]=open(p,*w.layers[i].frame,true);
        p.gr->resetContext();
        const GrGLFramebufferInfo framebuffer{0,0x8058 /*GL_RGBA8*/};
        auto target=GrBackendRenderTargets::MakeGL(width,height,0,8,framebuffer);
        auto surface=SkSurfaces::WrapBackendRenderTarget(p.gr.get(),target,kBottomLeft_GrSurfaceOrigin,kRGBA_8888_SkColorType,nullptr,nullptr);
        if(!surface){if(!check_lost(p))w.failed=true;return false;}
        auto* canvas=surface->getCanvas();
        const androdos_fit::Size area{width,height},picture=w.canvas_width>0 && w.canvas_height>0?androdos_fit::Size{w.canvas_width,w.canvas_height}:area;
        const bool fitted=picture!=area;
        const SkRect whole=SkRect::MakeWH(static_cast<float>(picture.width),static_cast<float>(picture.height));
        const SkSamplingOptions sampling=fitted?SkSamplingOptions(SkFilterMode::kLinear):SkSamplingOptions();
        if(fitted) {
            const auto place=androdos_fit::fit(picture,area);
            canvas->clear(SK_ColorBLACK);canvas->translate(static_cast<float>(place.left),static_cast<float>(place.top));
            canvas->scale(static_cast<float>(place.scale),static_cast<float>(place.scale));canvas->clipRect(whole,false);
            SkPaint white;white.setColor(SK_ColorWHITE);canvas->drawRect(whole,white);
            if(picture!=w.fitted || area!=w.fitted_in) {
                const auto box=androdos_fit::box(picture,area);
                emit("ANDRODOS_WINDOW_FIT=%dx%d in %dx%d at=%d,%d size=%dx%d by=gpu",picture.width,picture.height,width,height,box.left,box.top,box.width,box.height);
            }
            w.fitted=picture;w.fitted_in=area;
        } else {canvas->clear(SK_ColorWHITE);w.fitted={};}
        std::vector<IDXGIKeyedMutex*> held;
        for(size_t i=0;i<w.layers.size();++i) {
            const auto& layer=w.layers[i];
            if(layer.dim) {
                SkPaint dim;dim.setColor(SkColorSetARGB(static_cast<U8CPU>(std::clamp(layer.amount,0.0f,1.0f)*255.0f+0.5f),0,0,0));
                canvas->drawRect(whole,dim);
            }
            sk_sp<SkImage> image;
            if(layer.frame) {
                Opened* o=textures[i];
                if(!o || !o->gl_texture || o->mutex->AcquireSync(0,1000)!=S_OK)continue;
                held.push_back(o->mutex);
                GrGLTextureInfo info{0x0DE1 /*GL_TEXTURE_2D*/,o->gl_texture,0x8058 /*GL_RGBA8*/};
                auto backend=GrBackendTextures::MakeGL(layer.width,layer.height,skgpu::Mipmapped::kNo,info);
                image=SkImages::BorrowTextureFrom(p.gr.get(),backend,layer.frame->bottom_up?kBottomLeft_GrSurfaceOrigin:kTopLeft_GrSurfaceOrigin,
                    kRGBA_8888_SkColorType,kPremul_SkAlphaType,nullptr);
            } else if(!layer.pixels.empty()) {
                // The compositor's buffers are 32-bit BGRA, premultiplied (window_canvas.cpp).
                const SkPixmap pixels(SkImageInfo::Make(layer.width,layer.height,kBGRA_8888_SkColorType,kPremul_SkAlphaType),layer.pixels.data(),static_cast<size_t>(layer.width)*4);
                image=SkImages::RasterFromPixmap(pixels,nullptr,nullptr);
            }
            if(!image && !layer.has_color)continue;
            // The first layer (the window's own frame, or the black below a
            // window's own layers) replaces the canvas; the rest blend over it.
            SkPaint paint;if(i==0)paint.setBlendMode(SkBlendMode::kSrc);
            canvas->save();
            if(layer.clip)canvas->clipRect(SkRect::MakeLTRB(layer.clip_left,layer.clip_top,layer.clip_right,layer.clip_bottom),false);
            if(layer.has_color) {
                paint.setColor(SkColorSetA(static_cast<SkColor>(layer.color),0xFF));paint.setAlphaf(layer.alpha);
                canvas->drawRect(whole,paint);
            } else {
                if(layer.alpha<1.0f)paint.setAlphaf(layer.alpha);
                if(layer.dst_width>0 && layer.dst_height>0)
                    canvas->drawImageRect(image,SkRect::MakeXYWH(layer.dst_left,layer.dst_top,layer.dst_width,layer.dst_height),sampling,&paint);
                else canvas->drawImage(image,static_cast<float>(layer.x),static_cast<float>(layer.y),sampling,&paint);
            }
            canvas->restore();
        }
        // Submitted, not waited for: the swap orders the GPU work.
        p.gr->flushAndSubmit(surface.get(),GrSyncCpu::kNo);surface.reset();
        for(auto* mutex:held)mutex->ReleaseSync(0);
        if(check_lost(p))return false;
        // Resized while it was drawn (another thread's window): once more, a few times.
        RECT now{};
        if(attempt>=2 || !GetClientRect(w.window,&now) || now.right<=0 || now.bottom<=0 || (now.right==width && now.bottom==height))break;
    }
    if(w.want_readback.load()>0) {
        // Only while readWindow asks: glReadPixels of the default framebuffer
        // (rows bottom-up, RGBA).
        using BindFramebuffer=void (*)(unsigned,unsigned);using PixelStore=void (*)(unsigned,int);
        using ReadPixels=void (*)(int,int,int,int,unsigned,unsigned,void*);
        static const auto bind=reinterpret_cast<BindFramebuffer>(gl_proc(&p.egl,"glBindFramebuffer"));
        static const auto store=reinterpret_cast<PixelStore>(gl_proc(&p.egl,"glPixelStorei"));
        static const auto read=reinterpret_cast<ReadPixels>(gl_proc(&p.egl,"glReadPixels"));
        const int64_t read_started=androdos_frame::now_ns();
        std::vector<uint32_t> rgba(static_cast<size_t>(width)*height),bgra(rgba.size());
        bind(0x8D40,0);store(0x0D02,0);store(0x0D05,4);read(0,0,width,height,0x1908,0x1401,rgba.data());
        p.gr->resetContext();
        for(int row=0;row<height;++row)for(int col=0;col<width;++col) {
            const uint32_t c=rgba[static_cast<size_t>(height-1-row)*width+col];  // bytes R,G,B,A
            bgra[static_cast<size_t>(row)*width+col]=(c&0xFF00FF00u)|((c&0xFF)<<16)|((c>>16)&0xFF);
        }
        {std::lock_guard<std::mutex> hold(w.readback_lock);w.readback=std::move(bgra);w.readback_width=width;w.readback_height=height;}
        frame_counts().presenter_readbacks.fetch_add(1);
        if(timed)stage(AndroDosStagePresentReadback,androdos_frame::now_ns()-read_started);
    }
    if(!p.egl.swapBuffers(p.display,w.surface)) {
        const EGLint error=p.egl.getError();
        if(error==EGL_CONTEXT_LOST)release_all(p,"egl-context-lost");
        if(check_lost(p) || p.lost.load())return false;
        std::fprintf(stderr,"ANDRODOS_GPU_SWAP_ERROR=0x%x\n",error);w.failed=true;return false;
    }
    if(w.presented.fetch_add(1)==0 || width!=w.presented_width || height!=w.presented_height) {
        std::fprintf(stderr,"ANDRODOS_GPU_WINDOW_PRESENT_SIZE=%dx%d frame=%dx%d\n",width,height,w.layers[0].width,w.layers[0].height);std::fflush(stderr);
        w.presented_width=width;w.presented_height=height;
    }
    if(timed && timed->frame_start_ns>0) {
        const int64_t swapped=androdos_frame::now_ns();
        stage(AndroDosStagePresentWait,started-timed->queued_ns);stage(AndroDosStagePresent,swapped-started);
        stage(AndroDosStageTotal,swapped-timed->frame_start_ns);
        if(const int64_t vblank=androdos_frame::next_vblank_ns(swapped)) {
            stage(AndroDosStageDisplay,vblank-swapped);stage(AndroDosStageToScreen,vblank-timed->frame_start_ns);
        }
    }
    return true;
}
DWORD WINAPI presenter_main(void*) {
    auto& p=presenter();
    shader_scope=kScopePresenter;
    const int64_t opening=steady_ns();
    p.usable=initialize(p);
    p.display_ns=steady_ns()-opening;
    SetEvent(p.ready);
    for(;;) {
        Task task;
        {
            std::unique_lock<std::mutex> hold(p.lock);
            p.wake.wait(hold,[&]{return p.quit || !p.tasks.empty();});
            if(p.tasks.empty())break;
            task=std::move(p.tasks.front());p.tasks.pop_front();
        }
        auto* w=task.window;
        switch(task.kind) {
        case Task::Create:{
            const EGLint attributes[]={EGL_NONE};
            p.windows.push_back(w);
            w->surface=p.usable && !p.lost.load()?p.egl.createWindowSurface(p.display,p.config,reinterpret_cast<EGLNativeWindowType>(w->window),attributes):EGL_NO_SURFACE;
            if(w->surface==EGL_NO_SURFACE){w->failed=true;std::fprintf(stderr,"ANDRODOS_GPU_WINDOW_SURFACE_ERROR=0x%x\n",p.usable?p.egl.getError():0);}
            else std::fprintf(stderr,"ANDRODOS_GPU_WINDOW_SURFACE=created\n");
            std::fflush(stderr);break;}
        case Task::Present:
            w->layers=std::move(task.layers);w->canvas_width=task.width;w->canvas_height=task.height;
            if(p.usable)present(p,*w,task.frame_start_ns>0?&task:nullptr);
            break;
        case Task::Repaint:
            if(p.usable)present(p,*w);
            break;
        case Task::Read:
            *task.result=p.usable && read_frame(p,*task.frame,task.out)?1:0;
            SetEvent(task.done);
            break;
        case Task::Wait:
            SetEvent(task.reached.get());
            break;
        case Task::Lose:
            // Test only (ANDRODOS_GPU_TEST=device-lost): this context is lost as
            // by a GPU reset; the next present finds it lost.
            if(p.usable && !p.lost.load() && make_current(p,p.idle)) {
                const bool done=lose_current_context(p.egl);
                emit("ANDRODOS_GPU_TEST_LOSE=presenter %s\n",done?"context-lost":"unsupported");
                if(!done)release_all(p,"test-fault");
            }
            break;
        case Task::Lost:
            // HWUI found the device lost: so is this one on the same adapter.
            // Its own context says how (reset status), else HWUI's report counts.
            if(p.usable && !p.lost.load() && !check_lost(p))release_all(p,"reported-by-hwui");
            break;
        case Task::Destroy:
            p.windows.erase(std::remove(p.windows.begin(),p.windows.end(),w),p.windows.end());
            w->layers.clear();  // its shared frames' references
            if(w->surface!=EGL_NO_SURFACE) {
                make_current(p,p.idle);
                p.egl.destroySurface(p.display,w->surface);w->surface=EGL_NO_SURFACE;
            }
            SetEvent(task.done);  // the caller frees the window record
            break;
        }
    }
    if(p.usable) {
        if(!p.lost.load())make_current(p,p.idle);
        for(auto& o:p.opened)close_opened(p,o);
        p.opened.clear();
        if(p.staging){p.staging->Release();p.staging=nullptr;}
        if(p.d3d){p.d3d->Release();p.d3d=nullptr;}
        if(p.lost.load())p.gr->abandonContext();else p.gr->releaseResourcesAndAbandonContext();
        p.gr.reset();
        p.egl.makeCurrent(p.display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);p.current=EGL_NO_SURFACE;
        p.egl.destroyContext(p.display,p.context);p.egl.destroySurface(p.display,p.idle);p.egl.terminate(p.display);p.egl.releaseThread();
    }
    return 0;
}
// A window's present that the presenter has not started yet is replaced by the
// window's next one, which shows what is newer: a slow presenter must not
// collect copies of full windows (Organic Maps with a large sheet over the map
// ran out of its memory here). The replaced one counts as presented.
void queue(Task&& task) {
    auto& p=presenter();
    {
        std::lock_guard<std::mutex> hold(p.lock);
        const auto shows=[](const Task& t){return t.kind==Task::Present || t.kind==Task::Repaint;};
        if(shows(task) && !p.tasks.empty() && shows(p.tasks.back()) && p.tasks.back().window==task.window) {
            task.window->presented.fetch_add(1);
            if(task.kind==Task::Present)p.tasks.back()=std::move(task);
        }
        else p.tasks.push_back(std::move(task));
    }
    p.wake.notify_one();
}
// Waits for a queued task, handling messages sent to this thread meanwhile
// (the window thread's DXGI messages), as window destruction does.
void wait_handling_sent_messages(HANDLE done) {
    for(;;) {
        const DWORD result=MsgWaitForMultipleObjects(1,&done,FALSE,INFINITE,QS_SENDMESSAGE);
        if(result==WAIT_OBJECT_0)break;
        MSG message;PeekMessageW(&message,nullptr,0,0,PM_NOREMOVE|PM_QS_SENDMESSAGE);  // dispatches sent messages only
    }
}
}
// Starts the presenter thread and its EGL display once; false (CPU path)
// when ANDRODOS_GPU is not set or EGL cannot start.
extern "C" __declspec(dllexport) int AndroDosGpuPresenterStart() {
    auto& p=presenter();
    std::lock_guard<std::mutex> hold(p.lock);
    if(!p.started) {
        p.started=true;p.ready=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        p.thread=p.ready?CreateThread(nullptr,0,presenter_main,nullptr,0,nullptr):nullptr;
        if(p.thread)WaitForSingleObject(p.ready,INFINITE);
    }
    return p.thread && p.usable?1:0;
}
// Window thread: a window surface for a new window (created asynchronously).
extern "C" __declspec(dllexport) AndroDosGpuWindow* AndroDosGpuWindowCreate(HWND window) {
    if(!window || lost() || !AndroDosGpuPresenterStart())return nullptr;
    auto* w=new AndroDosGpuWindow;w->window=window;
    Task task;task.kind=Task::Create;task.window=w;queue(std::move(task));
    return w;
}
// Window thread: queues the window's layers (A6: shared frames are retained,
// pixels copied) on a white canvas of canvas_width x canvas_height. A6
// frame stages: frame_start_ns is the frame's start (frame_clock.h) for its
// first present, 0 for a repaint of it.
extern "C" __declspec(dllexport) int AndroDosGpuWindowPresentLayers(AndroDosGpuWindow* w,const AndroDosGpuLayer* layers,int count,int canvas_width,int canvas_height,int64_t frame_start_ns) try {
    if(!w || !layers || count<=0 || count>64 || canvas_width<=0 || canvas_height<=0 || canvas_width>16384 || canvas_height>16384)return 0;
    Task task;task.kind=Task::Present;task.window=w;task.width=canvas_width;task.height=canvas_height;
    task.frame_start_ns=frame_start_ns;task.queued_ns=androdos_frame::now_ns();
    for(int i=0;i<count;++i) {
        const auto& from=layers[i];
        if(from.width<=0 || from.height<=0 || from.width>16384 || from.height>16384 || (!from.frame && !from.pixels && !from.has_color))return 0;
        if(from.dst_width<0 || from.dst_height<0 || from.dst_width>65536 || from.dst_height>65536)return 0;
        Layer layer;layer.width=from.width;layer.height=from.height;layer.x=from.x;layer.y=from.y;layer.dim=from.dim_behind!=0;layer.amount=from.dim;
        layer.dst_left=from.dst_left;layer.dst_top=from.dst_top;layer.dst_width=from.dst_width;layer.dst_height=from.dst_height;
        layer.clip=from.clip_set!=0;layer.clip_left=from.clip_left;layer.clip_top=from.clip_top;layer.clip_right=from.clip_right;layer.clip_bottom=from.clip_bottom;
        layer.alpha=std::clamp(from.alpha,0.0f,1.0f);layer.has_color=from.has_color!=0;layer.color=from.color;
        if(from.frame)layer.frame=hold_frame(from.frame);
        else if(from.pixels)layer.pixels.assign(from.pixels,from.pixels+static_cast<size_t>(from.width)*from.height);
        task.layers.push_back(std::move(layer));
    }
    queue(std::move(task));return 1;
}
// No memory for the copy: the caller paints the window itself (GDI).
catch(const std::bad_alloc&) {return 0;}
// Window thread: queues a copy of a top-down 32-bit BGRA frame for the window.
extern "C" __declspec(dllexport) int AndroDosGpuWindowPresentFrame(AndroDosGpuWindow* w,const uint32_t* pixels,int width,int height,int stride,int64_t frame_start_ns) try {
    if(!w || !pixels || width<=0 || height<=0 || stride<width*4 || width>16384 || height>16384)return 0;
    Task task;task.kind=Task::Present;task.window=w;task.width=width;task.height=height;
    task.frame_start_ns=frame_start_ns;task.queued_ns=androdos_frame::now_ns();
    Layer layer;layer.width=width;layer.height=height;layer.pixels.resize(static_cast<size_t>(width)*height);
    for(int row=0;row<height;++row)std::memcpy(layer.pixels.data()+static_cast<size_t>(row)*width,reinterpret_cast<const uint8_t*>(pixels)+static_cast<size_t>(row)*stride,static_cast<size_t>(width)*4);
    task.layers.push_back(std::move(layer));
    queue(std::move(task));return 1;
}
catch(const std::bad_alloc&) {return 0;}
// The same, untimed.
extern "C" __declspec(dllexport) int AndroDosGpuWindowPresent(AndroDosGpuWindow* w,const uint32_t* pixels,int width,int height,int stride) {
    return AndroDosGpuWindowPresentFrame(w,pixels,width,height,stride,0);
}
// A6 frame stages: where the presenter records its stages (the compositor's).
extern "C" __declspec(dllexport) void AndroDosGpuSetStageSink(AndroDosStageSink sink){stage_sink.store(sink);}
// A6 shared frames, any thread: a frame's pixels (top-down BGRA), read by the
// presenter thread; 1 if read. reason: AndroDosFrameRead (counted).
extern "C" __declspec(dllexport) int AndroDosGpuFrameRead(AndroDosGpuFrame* frame,uint32_t* out,int width,int height,int reason) {
    if(!frame || !out || width!=frame->width || height!=frame->height)return 0;
    auto& p=presenter();
    {std::lock_guard<std::mutex> hold(p.lock);if(!p.thread || p.quit)return 0;}
    HANDLE done=CreateEventW(nullptr,TRUE,FALSE,nullptr);if(!done)return 0;
    auto held=hold_frame(frame);int result=0;
    Task task;task.kind=Task::Read;task.frame=frame;task.out=out;task.result=&result;task.done=done;queue(std::move(task));
    wait_handling_sent_messages(done);CloseHandle(done);
    if(result && reason>=0 && reason<kReadReasons)frame_counts().reads[reason].fetch_add(1);
    return result;
}
extern "C" __declspec(dllexport) void AndroDosGpuFrameRelease(AndroDosGpuFrame* frame){frame_release(frame);}
// A6: readWindow asks for the swap chain's pixels at each present (1), and
// stops asking (0).
extern "C" __declspec(dllexport) void AndroDosGpuWindowWantReadback(AndroDosGpuWindow* w,int on) {
    if(!w)return;
    if(on)w->want_readback.fetch_add(1);else if(w->want_readback.fetch_sub(1)<=0)w->want_readback.store(0);
}
// Window thread: the presenter reached what is queued now. At most the given
// time (a slow device must not hold the window), handling sent messages.
extern "C" __declspec(dllexport) int AndroDosGpuWindowWait(AndroDosGpuWindow* w,int milliseconds) {
    if(!w || milliseconds<=0 || presenter().lost.load())return 0;
    HANDLE event=CreateEventW(nullptr,TRUE,FALSE,nullptr);if(!event)return 0;
    const std::shared_ptr<void> reached(event,[](void* e){CloseHandle(e);});
    Task task;task.kind=Task::Wait;task.reached=reached;queue(std::move(task));
    const ULONGLONG until=GetTickCount64()+static_cast<ULONGLONG>(milliseconds);
    for(;;) {
        const ULONGLONG now=GetTickCount64();
        const DWORD result=MsgWaitForMultipleObjects(1,&event,FALSE,now<until?static_cast<DWORD>(until-now):0,QS_SENDMESSAGE);
        if(result==WAIT_OBJECT_0)return 1;
        if(result!=WAIT_OBJECT_0+1 || now>=until)return 0;
        MSG message;PeekMessageW(&message,nullptr,0,0,PM_NOREMOVE|PM_QS_SENDMESSAGE);  // dispatches sent messages only
    }
}
// Window thread: present the last frame again (WM_PAINT).
extern "C" __declspec(dllexport) void AndroDosGpuWindowRepaint(AndroDosGpuWindow* w) {
    if(!w)return;Task task;task.kind=Task::Repaint;task.window=w;queue(std::move(task));
}
extern "C" __declspec(dllexport) uint64_t AndroDosGpuWindowPresented(AndroDosGpuWindow* w){return w?w->presented.load():0;}
// Any thread: copies what the GPU drew for the last present read back (top-
// down BGRA, the window surface's size) into out when it is width x height.
extern "C" __declspec(dllexport) int AndroDosGpuWindowReadback(AndroDosGpuWindow* w,uint32_t* out,int width,int height) {
    if(!w || !out)return 0;
    std::lock_guard<std::mutex> hold(w->readback_lock);
    if(w->readback_width!=width || w->readback_height!=height || w->readback.empty())return 0;
    std::memcpy(out,w->readback.data(),w->readback.size()*4);return 1;
}
// Window thread, before the HWND is destroyed: the presenter releases the
// window surface; messages sent to this thread meanwhile are handled.
extern "C" __declspec(dllexport) void AndroDosGpuWindowDestroy(AndroDosGpuWindow* w) {
    if(!w)return;
    HANDLE done=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if(!done)return;  // the record is leaked rather than freed while queued
    Task task;task.kind=Task::Destroy;task.window=w;task.done=done;queue(std::move(task));
    wait_handling_sent_messages(done);
    CloseHandle(done);delete w;
}
// Window thread: the presenter lost its device; windows are painted with GDI.
extern "C" __declspec(dllexport) int AndroDosGpuPresenterLost(){return presenter().lost.load()?1:0;}
namespace androdos_gpu {
// Test only (ANDRODOS_GPU_TEST=device-lost, from HWUI's EGL): the presenter's
// context is lost too, as a GPU reset loses every context on the device.
void presenter_lose_for_test() {
    auto& p=presenter();{std::lock_guard<std::mutex> hold(p.lock);if(!p.started)return;}
    Task task;task.kind=Task::Lose;queue(std::move(task));
}
// HWUI's EGL found the device lost: the presenter releases its window
// surfaces now (a flip-model swap chain would otherwise keep covering the
// window that GDI paints from then on).
void presenter_device_lost() {
    auto& p=presenter();{std::lock_guard<std::mutex> hold(p.lock);if(!p.started)return;}
    Task task;task.kind=Task::Lost;queue(std::move(task));
}
}
namespace {
// A6: what the presenter and HWUI's RenderThread compiled, the shader cache
// (saved), and how frames reached the screen; once per process, when the
// activity host returns (with ANDRODOS_FRAME_STATS: an app process can end
// right after it, with its threads left) or at the presenter's shutdown.
std::atomic<bool> reported{false};
void report(Presenter& p) {
    if(reported.exchange(true))return;
    print_shader_times("presenter",kScopePresenter,p.display_ns);if(auto hwui=hwui_shader_report.load())hwui();
    ShaderCache::get().finish();
    auto& c=frame_counts();
    std::fprintf(stderr,"ANDRODOS_GPU_FRAMES=shared=%llu readback=%llu fallback=%llu reads=capture:%llu,window:%llu,compose:%llu presenter_readbacks=%llu\n",
        static_cast<unsigned long long>(c.shared.load()),static_cast<unsigned long long>(c.readback.load()),static_cast<unsigned long long>(c.fallback.load()),
        static_cast<unsigned long long>(c.reads[kReadCapture].load()),static_cast<unsigned long long>(c.reads[kReadWindow].load()),
        static_cast<unsigned long long>(c.reads[kReadCompose].load()),static_cast<unsigned long long>(c.presenter_readbacks.load()));
    std::fflush(stderr);
}
}
extern "C" __declspec(dllexport) void AndroDosGpuReport() {
    auto& p=presenter();bool running=false;
    {std::lock_guard<std::mutex> hold(p.lock);running=p.thread && p.usable;}
    if(running)report(p);
}
// After the window thread ended: the presenter releases EGL and stops.
extern "C" __declspec(dllexport) void AndroDosGpuPresenterShutdown() {
    auto& p=presenter();HANDLE thread=nullptr;
    {std::lock_guard<std::mutex> hold(p.lock);thread=p.thread;p.quit=true;}
    p.wake.notify_one();
    if(thread){WaitForSingleObject(thread,INFINITE);CloseHandle(thread);}
    std::lock_guard<std::mutex> hold(p.lock);
    if(p.thread && p.usable)report(p);
    p.thread=nullptr;
}
