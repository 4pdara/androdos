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
// other. The presenter never sends a message to a window.
//
// Device loss (A5 milestone 3): when a present finds its context lost (GL
// reset status, Direct3D removed device), the presenter releases every
// window surface, stops presenting and asks each window to repaint; the
// compositor then paints them with GDI (AndroDosGpuPresenterLost), as on the
// CPU path, and new windows get no surface.
#include "gpu_egl.h"
#include "frame_clock.h"
#include "framework_gpu.h"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLAssembleInterface.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLDirectContext.h"

bool AndroDosResourceIsContained();
struct AndroDosGpuWindow {
    HWND window=nullptr;
    EGLSurface surface=EGL_NO_SURFACE;
    bool failed=false;
    std::vector<uint32_t> last;int last_width=0,last_height=0;  // presenter thread only
    std::atomic<uint64_t> presented{0};int presented_width=0,presented_height=0;  // presenter thread only
    // What the GPU drew into the window surface's back buffer for the last
    // present (read before the swap), top-down 32-bit BGRA, for readWindow.
    std::mutex readback_lock;std::vector<uint32_t> readback;int readback_width=0,readback_height=0;
};
namespace {
using namespace androdos_gpu;
struct Task {
    enum Kind{Create,Present,Repaint,Destroy,Lose,Lost} kind;
    AndroDosGpuWindow* window=nullptr;
    std::vector<uint32_t> pixels;int width=0,height=0;
    HANDLE done=nullptr;
    // A6 frame stages: when it was queued, and the frame's start (0: a
    // repaint or an untimed present, which records no stage).
    int64_t queued_ns=0,frame_start_ns=0;
};
std::atomic<AndroDosStageSink> stage_sink{nullptr};
void stage(int which,int64_t ns){if(auto sink=stage_sink.load())sink(which,ns);}
struct Presenter {
    std::mutex lock;std::condition_variable wake;std::deque<Task> tasks;bool quit=false;
    HANDLE thread=nullptr;HANDLE ready=nullptr;bool started=false,usable=false;
    Egl egl;EGLDisplay display=EGL_NO_DISPLAY;EGLConfig config=nullptr;EGLContext context=EGL_NO_CONTEXT;EGLSurface idle=EGL_NO_SURFACE;
    sk_sp<GrDirectContext> gr;
    std::vector<AndroDosGpuWindow*> windows;  // with a surface request (presenter thread)
    std::atomic<bool> lost{false};
    int64_t display_ns=0;  // A6: the presenter's display, context and Skia start
};
Presenter& presenter(){static Presenter* instance=new Presenter;return *instance;}  // process lifetime
bool initialize(Presenter& p) {
    if(!gpu_selected() || lost())return false;
    if(!AndroDosResourceIsContained() || !load_egl(p.egl))return false;
    bool warp=false;p.display=open_display(p.egl,selected(),warp);if(p.display==EGL_NO_DISPLAY)return false;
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
    if(p.idle==EGL_NO_SURFACE || !p.egl.makeCurrent(p.display,p.idle,p.idle,p.context))return false;
    auto gl=GrGLMakeAssembledInterface(&p.egl,gl_proc);if(!gl)return false;
    p.gr=GrDirectContexts::MakeGL(gl);if(!p.gr)return false;
    std::fprintf(stderr,"ANDRODOS_GPU_PRESENTER=%s|%s\n",warp?"d3d11-warp":"d3d11-hardware",adapter_of(p.egl,p.display).c_str());std::fflush(stderr);
    return true;
}
// The device is lost: every window surface is released and each window
// repaints itself (the compositor paints lost windows with GDI).
void release_all(Presenter& p,const char* signal) {
    if(p.lost.exchange(true))return;
    mark_lost("presenter",signal);
    p.egl.makeCurrent(p.display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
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
// Draws the window's frame 1:1 into the default framebuffer of its window
// surface (top-left aligned, the rest white as in the GDI path) and swaps.
// A6 frame stages: timed (the frame's first present) records the presenter's
// stages for it.
bool present(Presenter& p,AndroDosGpuWindow& w,const Task* timed=nullptr) {
    const int64_t started=androdos_frame::now_ns();
    if(p.lost.load() || w.failed || w.surface==EGL_NO_SURFACE || w.last.empty())return false;
    if(!p.egl.makeCurrent(p.display,w.surface,w.surface,p.context)){if(!check_lost(p))w.failed=true;return false;}
    if(check_lost(p))return false;
    EGLint width=0,height=0;p.egl.querySurface(p.display,w.surface,EGL_WIDTH,&width);p.egl.querySurface(p.display,w.surface,EGL_HEIGHT,&height);
    // The swap chain keeps the client size it was made with until a swap
    // notices the change (and that swap is stretched): a window whose client
    // area changed gets a new surface first. GetClientRect sends no message.
    RECT client{};
    if(GetClientRect(w.window,&client) && client.right>0 && client.bottom>0 && (client.right!=width || client.bottom!=height)) {
        p.egl.makeCurrent(p.display,p.idle,p.idle,p.context);
        p.egl.destroySurface(p.display,w.surface);
        const EGLint attributes[]={EGL_NONE};
        w.surface=p.egl.createWindowSurface(p.display,p.config,reinterpret_cast<EGLNativeWindowType>(w.window),attributes);
        if(w.surface==EGL_NO_SURFACE || !p.egl.makeCurrent(p.display,w.surface,w.surface,p.context)){if(!check_lost(p))w.failed=true;return false;}
        p.egl.querySurface(p.display,w.surface,EGL_WIDTH,&width);p.egl.querySurface(p.display,w.surface,EGL_HEIGHT,&height);
    }
    if(width<=0 || height<=0)return false;
    p.gr->resetContext();
    const GrGLFramebufferInfo framebuffer{0,0x8058 /*GL_RGBA8*/};
    auto target=GrBackendRenderTargets::MakeGL(width,height,0,8,framebuffer);
    auto surface=SkSurfaces::WrapBackendRenderTarget(p.gr.get(),target,kBottomLeft_GrSurfaceOrigin,kRGBA_8888_SkColorType,nullptr,nullptr);
    if(!surface){if(!check_lost(p))w.failed=true;return false;}
    // The compositor's buffers are 32-bit BGRA, premultiplied (window_canvas.cpp).
    const SkPixmap pixels(SkImageInfo::Make(w.last_width,w.last_height,kBGRA_8888_SkColorType,kPremul_SkAlphaType),w.last.data(),static_cast<size_t>(w.last_width)*4);
    auto image=SkImages::RasterFromPixmap(pixels,nullptr,nullptr);
    auto* canvas=surface->getCanvas();canvas->clear(SK_ColorWHITE);
    SkPaint copy;copy.setBlendMode(SkBlendMode::kSrc);
    canvas->drawImage(image,0,0,SkSamplingOptions(),&copy);
    p.gr->flushAndSubmit(surface.get(),GrSyncCpu::kYes);surface.reset();
    if(check_lost(p))return false;
    {
        // glReadPixels of the default framebuffer: rows bottom-up, RGBA.
        using BindFramebuffer=void (*)(unsigned,unsigned);using PixelStore=void (*)(unsigned,int);
        using ReadPixels=void (*)(int,int,int,int,unsigned,unsigned,void*);
        static const auto bind=reinterpret_cast<BindFramebuffer>(gl_proc(&p.egl,"glBindFramebuffer"));
        static const auto store=reinterpret_cast<PixelStore>(gl_proc(&p.egl,"glPixelStorei"));
        static const auto read=reinterpret_cast<ReadPixels>(gl_proc(&p.egl,"glReadPixels"));
        const int64_t read_started=androdos_frame::now_ns();
        struct ReadbackStage{int64_t from;bool timed;~ReadbackStage(){if(timed)stage(AndroDosStagePresentReadback,androdos_frame::now_ns()-from);}}
            readback_stage{read_started,timed!=nullptr};
        std::vector<uint32_t> rgba(static_cast<size_t>(width)*height),bgra(rgba.size());
        bind(0x8D40,0);store(0x0D02,0);store(0x0D05,4);read(0,0,width,height,0x1908,0x1401,rgba.data());
        p.gr->resetContext();
        for(int row=0;row<height;++row)for(int col=0;col<width;++col) {
            const uint32_t c=rgba[static_cast<size_t>(height-1-row)*width+col];  // bytes R,G,B,A
            bgra[static_cast<size_t>(row)*width+col]=(c&0xFF00FF00u)|((c&0xFF)<<16)|((c>>16)&0xFF);
        }
        std::lock_guard<std::mutex> hold(w.readback_lock);w.readback=std::move(bgra);w.readback_width=width;w.readback_height=height;
    }
    if(!p.egl.swapBuffers(p.display,w.surface)) {
        const EGLint error=p.egl.getError();
        if(error==EGL_CONTEXT_LOST)release_all(p,"egl-context-lost");
        if(check_lost(p) || p.lost.load())return false;
        std::fprintf(stderr,"ANDRODOS_GPU_SWAP_ERROR=0x%x\n",error);w.failed=true;return false;
    }
    if(w.presented.fetch_add(1)==0 || width!=w.presented_width || height!=w.presented_height) {
        std::fprintf(stderr,"ANDRODOS_GPU_WINDOW_PRESENT_SIZE=%dx%d frame=%dx%d\n",width,height,w.last_width,w.last_height);std::fflush(stderr);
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
            w->last=std::move(task.pixels);w->last_width=task.width;w->last_height=task.height;
            if(p.usable)present(p,*w,task.frame_start_ns>0?&task:nullptr);
            break;
        case Task::Repaint:
            if(p.usable)present(p,*w);
            break;
        case Task::Lose:
            // Test only (ANDRODOS_GPU_TEST=device-lost): this context is lost as
            // by a GPU reset; the next present finds it lost.
            if(p.usable && !p.lost.load() && p.egl.makeCurrent(p.display,p.idle,p.idle,p.context)) {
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
            if(w->surface!=EGL_NO_SURFACE) {
                p.egl.makeCurrent(p.display,p.idle,p.idle,p.context);
                p.egl.destroySurface(p.display,w->surface);w->surface=EGL_NO_SURFACE;
            }
            SetEvent(task.done);  // the caller frees the window record
            break;
        }
    }
    if(p.usable) {
        if(p.lost.load())p.gr->abandonContext();else p.gr->releaseResourcesAndAbandonContext();
        p.gr.reset();
        p.egl.makeCurrent(p.display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
        p.egl.destroyContext(p.display,p.context);p.egl.destroySurface(p.display,p.idle);p.egl.terminate(p.display);p.egl.releaseThread();
    }
    return 0;
}
void queue(Task&& task) {
    auto& p=presenter();
    {std::lock_guard<std::mutex> hold(p.lock);p.tasks.push_back(std::move(task));}
    p.wake.notify_one();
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
// Window thread: queues a copy of a top-down 32-bit BGRA frame for the window.
// (A6 frame stages: frame_start_ns is the frame's start (frame_clock.h) for its
// first present, 0 for a repaint of it.)
extern "C" __declspec(dllexport) int AndroDosGpuWindowPresentFrame(AndroDosGpuWindow* w,const uint32_t* pixels,int width,int height,int stride,int64_t frame_start_ns) {
    if(!w || !pixels || width<=0 || height<=0 || stride<width*4 || width>16384 || height>16384)return 0;
    Task task;task.kind=Task::Present;task.window=w;task.width=width;task.height=height;
    task.frame_start_ns=frame_start_ns;task.queued_ns=androdos_frame::now_ns();
    task.pixels.resize(static_cast<size_t>(width)*height);
    for(int row=0;row<height;++row)std::memcpy(task.pixels.data()+static_cast<size_t>(row)*width,reinterpret_cast<const uint8_t*>(pixels)+static_cast<size_t>(row)*stride,static_cast<size_t>(width)*4);
    queue(std::move(task));return 1;
}
// The same, untimed.
extern "C" __declspec(dllexport) int AndroDosGpuWindowPresent(AndroDosGpuWindow* w,const uint32_t* pixels,int width,int height,int stride) {
    return AndroDosGpuWindowPresentFrame(w,pixels,width,height,stride,0);
}
// A6 frame stages: where the presenter records its stages (the compositor's).
extern "C" __declspec(dllexport) void AndroDosGpuSetStageSink(AndroDosStageSink sink){stage_sink.store(sink);}
// Window thread: present the last frame again (WM_PAINT).
extern "C" __declspec(dllexport) void AndroDosGpuWindowRepaint(AndroDosGpuWindow* w) {
    if(!w)return;Task task;task.kind=Task::Repaint;task.window=w;queue(std::move(task));
}
extern "C" __declspec(dllexport) uint64_t AndroDosGpuWindowPresented(AndroDosGpuWindow* w){return w?w->presented.load():0;}
// Any thread: copies what the GPU drew for the last present (top-down BGRA,
// the window surface's size) into out when it is width x height.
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
    for(;;) {
        const DWORD result=MsgWaitForMultipleObjects(1,&done,FALSE,INFINITE,QS_SENDMESSAGE);
        if(result==WAIT_OBJECT_0)break;
        MSG message;PeekMessageW(&message,nullptr,0,0,PM_NOREMOVE|PM_QS_SENDMESSAGE);  // dispatches sent messages only
    }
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
// After the window thread ended: the presenter releases EGL and stops.
extern "C" __declspec(dllexport) void AndroDosGpuPresenterShutdown() {
    auto& p=presenter();HANDLE thread=nullptr;
    {std::lock_guard<std::mutex> hold(p.lock);thread=p.thread;p.quit=true;}
    p.wake.notify_one();
    if(thread){WaitForSingleObject(thread,INFINITE);CloseHandle(thread);}
    std::lock_guard<std::mutex> hold(p.lock);
    // A6 shader time: what the presenter and HWUI's RenderThread compiled.
    if(p.thread && p.usable){print_shader_times("presenter",kScopePresenter,p.display_ns);if(auto hwui=hwui_shader_report.load())hwui();}
    p.thread=nullptr;
}
