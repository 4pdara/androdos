// SPDX-License-Identifier: Apache-2.0
// A5 GPU check (art/framework/GPU-HOST.md), run when the resource module
// registers. It decides the process's renderer (gpu_select.h): with the
// automatic selection (ANDRODOS_GPU unset or auto) on the chosen hardware
// adapter, with ANDRODOS_GPU=1|warp on the adapter asked for. Inside the
// AppContainer: ANGLE's libEGL/libGLESv2 (staged beside this module) give an
// EGL display on Direct3D 11; original Skia Ganesh draws through the OpenGL
// ES backend into the EGL pbuffer's default framebuffer, the way HWUI's
// SkiaOpenGLPipeline wraps a window surface's FBO 0. The pixels are compared
// with Skia's CPU raster of the same picture. The adapter is trusted only
// when they match; otherwise automatic selection draws on the CPU.
#include "gpu_egl.h"
#include "shader_cache.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>
#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkRRect.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkGradientShader.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLAssembleInterface.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLDirectContext.h"
#include "include/gpu/ganesh/gl/GrGLInterface.h"
#include "src/gpu/ganesh/GrProcessor.h"

bool AndroDosResourceIsContained();
namespace {
using namespace androdos_gpu;
// The picture drawn by both backends: exact solid and translucent fills,
// a gradient, anti-aliased geometry and a stroke.
void draw_scene(SkCanvas* canvas) {
    canvas->clear(SK_ColorWHITE);
    SkPaint solid;solid.setColor(SkColorSetARGB(255,200,30,40));canvas->drawRect(SkRect::MakeXYWH(8,8,72,40),solid);
    solid.setColor(SkColorSetARGB(255,20,120,220));canvas->drawRect(SkRect::MakeXYWH(96,8,64,64),solid);
    SkPaint translucent;translucent.setColor(SkColorSetARGB(128,0,160,60));canvas->drawRect(SkRect::MakeXYWH(40,30,90,30),translucent);
    const SkPoint points[2]={{8,96},{248,96}};const SkColor colors[2]={SK_ColorBLACK,SkColorSetARGB(255,255,200,0)};
    SkPaint gradient;gradient.setShader(SkGradientShader::MakeLinear(points,colors,nullptr,2,SkTileMode::kClamp));
    canvas->drawRect(SkRect::MakeXYWH(8,88,240,24),gradient);
    SkPaint aa;aa.setAntiAlias(true);aa.setColor(SkColorSetARGB(255,90,40,160));canvas->drawCircle(64,170,40,aa);
    canvas->save();canvas->translate(180,170);canvas->rotate(30);aa.setColor(SkColorSetARGB(255,10,140,140));
    canvas->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(-40,-25,80,50),10,10),aa);canvas->restore();
    SkPath path;path.moveTo(16,240);path.lineTo(120,212);path.lineTo(240,244);
    SkPaint stroke;stroke.setAntiAlias(true);stroke.setStyle(SkPaint::kStroke_Style);stroke.setStrokeWidth(5);stroke.setColor(SK_ColorBLACK);
    canvas->drawPath(path,stroke);
}
// The self-check on the choice's adapter: empty when the GPU's pixels match
// the CPU raster, else why not. A DefaultAdapter choice becomes Hardware or
// Warp (what the display opened on), and the adapter description is ANGLE's.
// A6 startup time (art/framework/GPU-HOST.md "Shader cache"): the adapter
// enumeration before the self-check, and its phases, on its COMPARE line.
int64_t select_ns=0;
std::string self_check(Choice& choice) {
    const int64_t check_started=steady_ns();
    struct Scope{int previous=shader_scope;Scope(){shader_scope=kScopeCheck;}~Scope(){shader_scope=previous;}} scope;
    if(!AndroDosResourceIsContained())return "not-contained";
    Egl egl;if(!load_egl(egl))return "angle-load-failed";
    bool warp=false;DisplayAttempt used;EGLDisplay display=open_display(egl,choice,warp,&used,true);
    const int64_t display_ns=steady_ns()-check_started;int64_t draw_ns=0;
    // A6 shader cache (shader_cache.h): the app's EGL blob cache, when the
    // engine named the app (run-app), so a second launch's check compiles nothing.
    ShaderCache::get().set_file_from_app_id();
    ShaderCache::get().attach(display,egl.queryString(display,EGL_EXTENSIONS),egl.getProcAddress("eglSetBlobCacheFuncsANDROID"));
    if(display==EGL_NO_DISPLAY)return "egl-initialize-failed";
    choice.attempt=used.name;
    // The presenter and HWUI open the same display as this check: without
    // the LUID when only ANGLE's default hardware adapter opened.
    if(choice.device==Device::Hardware && !used.luid)choice.has_luid=false;
    std::fprintf(stderr,"ANDRODOS_GPU_EGL=%s|%s|%s\n",warp?"d3d11-warp":"d3d11-hardware",text(egl.queryString(display,EGL_VENDOR)),text(egl.queryString(display,EGL_VERSION)));
    DXGI_ADAPTER_DESC desc{};unsigned level=0;const bool described=adapter_desc(egl,display,desc,level);
    const auto adapter=adapter_of(egl,display);
    if(!adapter.empty()) {
        std::fprintf(stderr,"ANDRODOS_GPU_ADAPTER=%s\n",adapter.c_str());
        choice.adapter=adapter+(choice.test_candidate?" (test candidate)":"");
    }
    if(choice.device==Device::DefaultAdapter)choice.device=warp || (described && desc.VendorId==0x1414)?Device::Warp:Device::Hardware;
    // Which request opened a hardware display, and whether ANGLE's adapter is
    // the one the selection chose (by LUID).
    if(choice.device==Device::Hardware) {
        const bool chosen=choice.luid.HighPart!=0 || choice.luid.LowPart!=0;
        emit("ANDRODOS_GPU_DISPLAY=attempt=%s luid=%s luid_match=%d",used.name,chosen?luid_text(choice.luid).c_str():"none",
            chosen && described && desc.AdapterLuid.HighPart==choice.luid.HighPart && desc.AdapterLuid.LowPart==choice.luid.LowPart?1:0);
    }
    EGLSurface surface=EGL_NO_SURFACE;EGLContext context=EGL_NO_CONTEXT;
    auto release=[&](const std::string& failure) {
        egl.makeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
        if(context!=EGL_NO_CONTEXT)egl.destroyContext(display,context);
        if(surface!=EGL_NO_SURFACE)egl.destroySurface(display,surface);
        egl.terminate(display);egl.releaseThread();
        return failure;
    };
    // An automatic choice never draws on Microsoft's software or virtual
    // adapters (the deny list), also not when ANGLE's default hardware
    // request (no LUID) fell back to one.
    if(choice.device==Device::Hardware && !choice.test_candidate && (!described || desc.VendorId==0x1414))return release("display-not-on-the-chosen-hardware");
    const EGLint config_attributes[]={EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_STENCIL_SIZE,8,
        EGL_SURFACE_TYPE,EGL_PBUFFER_BIT|EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_NONE};
    EGLConfig config=nullptr;EGLint configs=0;
    if(!egl.chooseConfig(display,config_attributes,&config,1,&configs) || configs!=1)return release("egl-config-unavailable");
    constexpr int kSize=256;
    const EGLint surface_attributes[]={EGL_WIDTH,kSize,EGL_HEIGHT,kSize,EGL_NONE};
    surface=egl.createPbufferSurface(display,config,surface_attributes);if(surface==EGL_NO_SURFACE)return release("egl-pbuffer-failed");
    const EGLint context_attributes[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    context=egl.createContext(display,config,EGL_NO_CONTEXT,context_attributes);if(context==EGL_NO_CONTEXT)return release("egl-context-failed");
    if(!egl.makeCurrent(display,surface,surface,context))return release("egl-make-current-failed");
    std::string failure;
    {
        auto gl=GrGLMakeAssembledInterface(&egl,gl_proc);
        using GetString=const unsigned char* (*)(unsigned);
        auto get_string=reinterpret_cast<GetString>(gl_proc(&egl,"glGetString"));
        if(!gl || !get_string)return release("gl-interface-failed");
        std::fprintf(stderr,"ANDRODOS_GPU_RENDERER=%s\nANDRODOS_GPU_GL=%s|%s\n",reinterpret_cast<const char*>(get_string(0x1F01)),
            reinterpret_cast<const char*>(get_string(0x1F00)),reinterpret_cast<const char*>(get_string(0x1F02)));
        auto gr=GrDirectContexts::MakeGL(gl);if(!gr)return release("skia-gl-context-failed");
        // The pbuffer's default framebuffer, as HWUI wraps a window surface.
        const GrGLFramebufferInfo framebuffer{0,0x8058 /*GL_RGBA8*/};
        auto target=GrBackendRenderTargets::MakeGL(kSize,kSize,0,8,framebuffer);
        auto info=SkImageInfo::Make(kSize,kSize,kRGBA_8888_SkColorType,kPremul_SkAlphaType,SkColorSpace::MakeSRGB());
        auto gpu=SkSurfaces::WrapBackendRenderTarget(gr.get(),target,kBottomLeft_GrSurfaceOrigin,kRGBA_8888_SkColorType,SkColorSpace::MakeSRGB(),nullptr);
        SkBitmap from_gpu,from_cpu;auto cpu=SkSurfaces::Raster(info);
        if(!gpu || !cpu)failure="skia-surface-failed";
        if(failure.empty()) {
            const int64_t drawing=steady_ns();
            draw_scene(gpu->getCanvas());gr->flushAndSubmit(gpu.get(),GrSyncCpu::kYes);
            draw_ns=steady_ns()-drawing;
            draw_scene(cpu->getCanvas());
            // Test only (ANDRODOS_GPU_TEST=self-check-fail): the reference
            // differs from what the GPU was asked to draw, so the comparison
            // below fails as it would for a GPU that draws wrongly.
            if(test_fault()==TestFault::SelfCheckFail){SkPaint wrong;wrong.setColor(SkColorSetARGB(255,0,200,0));cpu->getCanvas()->drawRect(SkRect::MakeXYWH(12,12,40,20),wrong);}
            if(!from_gpu.tryAllocPixels(info) || !gpu->readPixels(from_gpu,0,0) || !from_cpu.tryAllocPixels(info) || !cpu->readPixels(from_cpu,0,0))failure="readback-failed";
        }
        if(failure.empty()) {
            // Raw GL readback of one solid pixel: the EGL surface itself holds the drawing.
            using ReadPixels=void (*)(int,int,int,int,unsigned,unsigned,void*);
            auto read_pixels=reinterpret_cast<ReadPixels>(gl_proc(&egl,"glReadPixels"));
            using BindFramebuffer=void (*)(unsigned,unsigned);using PixelStore=void (*)(unsigned,int);
            auto bind_framebuffer=reinterpret_cast<BindFramebuffer>(gl_proc(&egl,"glBindFramebuffer"));
            auto pixel_store=reinterpret_cast<PixelStore>(gl_proc(&egl,"glPixelStorei"));
            unsigned char raw[4]{};
            if(read_pixels && bind_framebuffer && pixel_store) {
                bind_framebuffer(0x8D40 /*GL_FRAMEBUFFER*/,0);pixel_store(0x0D02 /*GL_PACK_ROW_LENGTH*/,0);pixel_store(0x0D05 /*GL_PACK_ALIGNMENT*/,4);
                read_pixels(40,kSize-1-20,1,1,0x1908,0x1401,raw);
                gr->resetContext();  // GL state changed outside Skia
            }
            const bool raw_ok=raw[0]==200 && raw[1]==30 && raw[2]==40 && raw[3]==255;
            int identical=0,within2=0,over8=0,max_difference=0;
            auto difference_at=[&](int x,int y){const auto a=*from_gpu.getAddr32(x,y),b=*from_cpu.getAddr32(x,y);int d=0;
                for(int shift=0;shift<32;shift+=8)d=std::max(d,std::abs(static_cast<int>((a>>shift)&0xff)-static_cast<int>((b>>shift)&0xff)));return d;};
            for(int y=0;y<kSize;++y)for(int x=0;x<kSize;++x) {
                const int difference=difference_at(x,y);
                max_difference=std::max(max_difference,difference);
                if(!difference)++identical;
                if(difference<=2)++within2;
                if(difference>8)++over8;
            }
            // Opaque interiors and the clear match exactly; translucent blends
            // (GPU blend unit versus CPU raster pipeline) within one level.
            const SkIPoint exact[]={{40,20},{20,20},{150,20},{250,5},{64,170},{180,170}},blended[]={{60,40},{100,45}};
            bool interiors=true;
            for(const auto& p:exact)interiors=interiors && difference_at(p.fX,p.fY)==0;
            for(const auto& p:blended)interiors=interiors && difference_at(p.fX,p.fY)<=1;
            const int total=kSize*kSize;
            auto& shaders=shader_times(kScopeCheck);
            std::fprintf(stderr,"ANDRODOS_GPU_COMPARE=pixels=%d identical=%d within2=%d over8=%d max=%d interiors=%d raw_gl=%d"
                " select_ms=%.1f check_ms=%.1f display_ms=%.1f draw_ms=%.1f programs=%u compile_ms=%.1f link_ms=%.1f\n",
                total,identical,within2,over8,max_difference,interiors?1:0,raw_ok?1:0,select_ns/1e6,(steady_ns()-check_started)/1e6,display_ns/1e6,draw_ns/1e6,
                shaders.programs.load(),shaders.compile_ns.load()/1e6,(shaders.link_ns.load()+shaders.wait_ns.load())/1e6);
            // Tolerance: anti-aliased edges are rasterized differently by the GPU
            // (MSAA-free analytic coverage) and the CPU; at most 2% of the pixels
            // may differ by more than 8 levels, and 97% must be within 2.
            if(!(raw_ok && interiors && within2*100>=total*97 && over8*100<=total*2))failure="self-check-mismatch";
        }
        gpu.reset();gr->flushAndSubmit(GrSyncCpu::kYes);gr->releaseResourcesAndAbandonContext();
    }
    // ANGLE stays loaded for the process (its D3D objects and threads).
    release(failure);
    return failure;
}
// Test only (ANDRODOS_GPU_TEST=concurrent-contexts, gpu_select.h): what an
// app process does when HWUI's RenderThread and the window presenter draw at
// the same time, each with a GrContext of its own.
//
// Skia allocates its fragment and transfer processors (every GrProcessor)
// from one pool for the whole process. Built for the Android framework
// (SK_BUILD_FOR_ANDROID_FRAMEWORK, which Skia's Android configuration
// defines) the pool takes no lock, because a device process has one
// GrContext. Here the window presenter has one too, so the processors of two
// threads came from the unlocked pool at once: the intermittent crashes in
// HWUI's flush (heap corruption 0xC0000374 freeing a processor, a processor
// destroyed twice, a call through a corrupted vtable while building a
// program) until windows-skia-gpu.patch locked it.
//
// 1. The pool: four threads allocate, fill, check and free processor-sized
//    blocks through GrProcessor's own operator new/delete. Every block must
//    still hold what its thread wrote when that thread frees it.
// 2. Three GrContexts, each on its own thread with its own ANGLE display
//    (as HWUI's and the presenter's are distinct), draw frames with clipped
//    gradients (fragment processors on every draw) at the same time; the last
//    frame of each is the self-check's picture, compared with the CPU raster
//    under the self-check's rules.
struct PoolCount{std::atomic<uint64_t> blocks{0},corrupt{0};};
uint64_t pool_tag(int index,int round,int block){return (static_cast<uint64_t>(index+1)<<56)|(static_cast<uint64_t>(round)<<16)|static_cast<uint64_t>(block);}
void pool_thread(int index,int rounds,int threads,std::atomic<int>& started,PoolCount& count) {
    constexpr int kBlocks=48;constexpr uint64_t kStep=0x9E3779B97F4A7C15ull;
    void* live[kBlocks]{};size_t sizes[kBlocks]{};uint64_t blocks=0,corrupt=0;
    started.fetch_add(1);
    while(started.load()<threads)std::this_thread::yield();
    for(int round=0;round<rounds;++round) {
        for(int i=0;i<kBlocks;++i) {
            sizes[i]=16+8*static_cast<size_t>((i*7+round+index)%30);
            live[i]=GrProcessor::operator new(sizes[i]);
            auto* words=static_cast<uint64_t*>(live[i]);
            for(size_t w=0;w<sizes[i]/8;++w)words[w]=pool_tag(index,round,i)^(w*kStep);
        }
        for(int i=0;i<kBlocks;++i) {
            const auto* words=static_cast<const uint64_t*>(live[i]);
            for(size_t w=0;w<sizes[i]/8;++w)if(words[w]!=(pool_tag(index,round,i)^(w*kStep))){++corrupt;break;}
        }
        for(int i=0;i<kBlocks;i+=2)GrProcessor::operator delete(live[i]);
        for(int i=kBlocks-1;i>0;i-=2)GrProcessor::operator delete(live[i]);
        blocks+=kBlocks;
    }
    count.blocks.fetch_add(blocks);count.corrupt.fetch_add(corrupt);
}
struct ContextRun{std::string failure;int frames=0,identical=0,within2=0,over8=0,max_difference=0;bool interiors=false;};
// One GrContext on this thread, on an ANGLE display of its own
// (EGL_PLATFORM_ANGLE_DISPLAY_KEY_ANGLE), as HWUI's and the presenter's are.
void context_thread(Egl* egl_pointer,const Choice* choice,int index,int frames,int threads,std::atomic<int>* started,ContextRun* result) {
    Egl& egl=*egl_pointer;ContextRun& run=*result;
    constexpr EGLint kDisplayKey=0x34DC;  // EGL_PLATFORM_ANGLE_DISPLAY_KEY_ANGLE
    constexpr int kSize=256;
    std::vector<intptr_t> list;platform_attributes(*choice,choice->device==Device::Warp,list);
    std::vector<EGLint> attributes;for(const auto value:list)attributes.push_back(static_cast<EGLint>(value));
    attributes.insert(attributes.end(),{kDisplayKey,0x41440100+index,EGL_NONE});
    EGLDisplay display=egl.getPlatformDisplay(kPlatformAngle,EGL_DEFAULT_DISPLAY,attributes.data());
    EGLint major=0,minor=0;EGLSurface surface=EGL_NO_SURFACE;EGLContext context=EGL_NO_CONTEXT;
    bool waiting=true;
    auto finish=[&](const char* failure) {
        if(failure)run.failure=failure;
        if(waiting){started->fetch_add(threads);waiting=false;}  // never leaves the others waiting
        if(display!=EGL_NO_DISPLAY) {
            egl.makeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
            if(context!=EGL_NO_CONTEXT)egl.destroyContext(display,context);
            if(surface!=EGL_NO_SURFACE)egl.destroySurface(display,surface);
            egl.terminate(display);
        }
        egl.releaseThread();
    };
    if(display==EGL_NO_DISPLAY || !egl.initialize(display,&major,&minor)){display=EGL_NO_DISPLAY;return finish("egl-display-failed");}
    const EGLint config_attributes[]={EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_STENCIL_SIZE,8,
        EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_NONE};
    EGLConfig config=nullptr;EGLint configs=0;
    if(!egl.chooseConfig(display,config_attributes,&config,1,&configs) || configs!=1)return finish("egl-config-unavailable");
    const EGLint surface_attributes[]={EGL_WIDTH,kSize,EGL_HEIGHT,kSize,EGL_NONE};
    surface=egl.createPbufferSurface(display,config,surface_attributes);if(surface==EGL_NO_SURFACE)return finish("egl-pbuffer-failed");
    const EGLint context_attributes[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    context=egl.createContext(display,config,EGL_NO_CONTEXT,context_attributes);if(context==EGL_NO_CONTEXT)return finish("egl-context-failed");
    if(!egl.makeCurrent(display,surface,surface,context))return finish("egl-make-current-failed");
    {
        auto gl=GrGLMakeAssembledInterface(&egl,gl_proc);if(!gl)return finish("gl-interface-failed");
        auto gr=GrDirectContexts::MakeGL(gl);if(!gr)return finish("skia-gl-context-failed");
        const GrGLFramebufferInfo framebuffer{0,0x8058 /*GL_RGBA8*/};
        auto target=GrBackendRenderTargets::MakeGL(kSize,kSize,0,8,framebuffer);
        auto info=SkImageInfo::Make(kSize,kSize,kRGBA_8888_SkColorType,kPremul_SkAlphaType,SkColorSpace::MakeSRGB());
        auto gpu=SkSurfaces::WrapBackendRenderTarget(gr.get(),target,kBottomLeft_GrSurfaceOrigin,kRGBA_8888_SkColorType,SkColorSpace::MakeSRGB(),nullptr);
        auto cpu=SkSurfaces::Raster(info);
        if(!gpu || !cpu){gpu.reset();gr->releaseResourcesAndAbandonContext();return finish("skia-surface-failed");}
        // All contexts start drawing together.
        started->fetch_add(1);waiting=false;
        while(started->load()<threads)std::this_thread::yield();
        for(int frame=0;frame<frames;++frame) {
            // Every draw: an anti-aliased rounded clip and a gradient (a
            // fragment processor each), as a list of rounded cards has.
            auto* canvas=gpu->getCanvas();canvas->clear(SK_ColorWHITE);
            for(int k=0;k<48;++k) {
                const float x=static_cast<float>((k%8)*32),y=static_cast<float>((k/8)*40+(frame%5));
                const SkPoint points[2]={{x,y},{x+30,y+36}};
                const SkColor colors[2]={SkColorSetARGB(255,(k*37+frame)&0xff,(index*80)&0xff,(k*11)&0xff),SkColorSetARGB(200,20,(frame*9)&0xff,200)};
                SkPaint paint;paint.setAntiAlias(true);paint.setShader(SkGradientShader::MakeLinear(points,colors,nullptr,2,SkTileMode::kClamp));
                canvas->save();canvas->clipRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(x+1,y+1,28,34),6,6),true);
                canvas->drawRect(SkRect::MakeXYWH(x,y,30,36),paint);canvas->restore();
            }
            gr->flushAndSubmit(gpu.get(),GrSyncCpu::kNo);
            ++run.frames;
        }
        draw_scene(gpu->getCanvas());gr->flushAndSubmit(gpu.get(),GrSyncCpu::kYes);
        draw_scene(cpu->getCanvas());
        SkBitmap from_gpu,from_cpu;
        if(!from_gpu.tryAllocPixels(info) || !gpu->readPixels(from_gpu,0,0) || !from_cpu.tryAllocPixels(info) || !cpu->readPixels(from_cpu,0,0))run.failure="readback-failed";
        else {
            auto difference_at=[&](int x,int y){const auto a=*from_gpu.getAddr32(x,y),b=*from_cpu.getAddr32(x,y);int d=0;
                for(int shift=0;shift<32;shift+=8)d=std::max(d,std::abs(static_cast<int>((a>>shift)&0xff)-static_cast<int>((b>>shift)&0xff)));return d;};
            for(int y=0;y<kSize;++y)for(int x=0;x<kSize;++x) {
                const int difference=difference_at(x,y);run.max_difference=std::max(run.max_difference,difference);
                if(!difference)++run.identical;
                if(difference<=2)++run.within2;
                if(difference>8)++run.over8;
            }
            // The self-check's rules (above).
            const SkIPoint exact[]={{40,20},{20,20},{150,20},{250,5},{64,170},{180,170}},blended[]={{60,40},{100,45}};
            run.interiors=true;
            for(const auto& p:exact)run.interiors=run.interiors && difference_at(p.fX,p.fY)==0;
            for(const auto& p:blended)run.interiors=run.interiors && difference_at(p.fX,p.fY)<=1;
            const int total=kSize*kSize;
            if(!(run.interiors && run.within2*100>=total*97 && run.over8*100<=total*2))run.failure="pixels-differ";
        }
        gpu.reset();gr->flushAndSubmit(GrSyncCpu::kYes);gr->releaseResourcesAndAbandonContext();
    }
    finish(nullptr);
}
std::string concurrency_check(const Choice& choice) {
    Egl egl;if(!load_egl(egl))return "concurrency-angle-load-failed";
    constexpr int kPoolThreads=4,kPoolRounds=5000,kContexts=3,kFrames=40;
    PoolCount pool;
    {
        std::atomic<int> started{0};std::vector<std::thread> threads;
        for(int index=0;index<kPoolThreads;++index)threads.emplace_back(pool_thread,index,kPoolRounds,kPoolThreads,std::ref(started),std::ref(pool));
        for(auto& thread:threads)thread.join();
    }
    emit("ANDRODOS_GPU_CONCURRENT_POOL=threads=%d blocks=%llu corrupt=%llu",kPoolThreads,static_cast<unsigned long long>(pool.blocks.load()),
        static_cast<unsigned long long>(pool.corrupt.load()));
    std::vector<ContextRun> runs(kContexts);
    {
        std::atomic<int> started{0};std::vector<std::thread> threads;
        for(int index=0;index<kContexts;++index)threads.emplace_back(context_thread,&egl,&choice,index,kFrames,kContexts,&started,&runs[index]);
        for(auto& thread:threads)thread.join();
    }
    std::string failure=pool.corrupt.load()?"concurrency-pool-corrupt":"";
    for(size_t index=0;index<runs.size();++index) {
        const auto& run=runs[index];
        emit("ANDRODOS_GPU_CONCURRENT_CONTEXT=%zu frames=%d identical=%d within2=%d over8=%d max=%d interiors=%d result=%s",index,run.frames,run.identical,
            run.within2,run.over8,run.max_difference,run.interiors?1:0,run.failure.empty()?"passed":run.failure.c_str());
        if(failure.empty() && !run.failure.empty())failure="concurrency-context-"+run.failure;
    }
    emit("ANDRODOS_GPU_CONCURRENCY=%s pool_threads=%d pool_blocks=%llu contexts=%d frames=%d",failure.empty()?"passed":failure.c_str(),kPoolThreads,
        static_cast<unsigned long long>(pool.blocks.load()),kContexts,kFrames);
    return failure;
}
}
// Called when the resource module registers: selects the renderer and prints
// ANDRODOS_GPU_SELECT. False only when an explicit ANDRODOS_GPU=1|warp
// request cannot be met (the tests' switches; the run then fails).
bool AndroDosCheckGpu() {
    const int64_t selecting=steady_ns();
    Choice choice=candidate();
    select_ns=steady_ns()-selecting;
    if(choice.device==Device::Cpu){commit(choice);return true;}
    auto failure=self_check(choice);
    // Test only: the concurrency check after a passed self-check.
    if(failure.empty() && test_fault()==TestFault::ConcurrentContexts && (choice.device==Device::Warp || choice.device==Device::Hardware))
        failure=concurrency_check(choice);
    if(choice.test_candidate && choice.test=="luid-candidate") {
        // Test only: the hardware display request by LUID on the Basic Render
        // Driver opened and was self-checked; a software adapter is never
        // used automatically, so the process draws on the CPU either way.
        choice.device=Device::Cpu;choice.reason=failure.empty()?"luid-candidate-checked":failure;commit(choice);
        return true;
    }
    if(failure.empty()) {
        if(!choice.explicit_request)choice.reason="self-check-passed";
        std::fputs("ANDRODOS_FRAMEWORK_GPU=ANGLE-EGL-D3D11-pbuffer-Skia-Ganesh-GL-pixels-match-CPU\n",stderr);std::fflush(stderr);
        commit(choice);return true;
    }
    if(choice.explicit_request) {
        choice.device=Device::Cpu;choice.reason="explicit-request-failed:"+failure;commit(choice);
        return false;
    }
    // Automatic selection: any failure draws on the CPU.
    choice.device=Device::Cpu;choice.reason=failure;commit(choice);
    return true;
}
