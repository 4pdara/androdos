// SPDX-License-Identifier: Apache-2.0
// A5 GPU check (art/framework/GPU-HOST.md), run only when the engine forwards
// ANDRODOS_GPU (1: the default D3D11 adapter, falling back to WARP; warp: WARP).
// Inside the AppContainer: ANGLE's libEGL/libGLESv2 (staged beside this module)
// give an EGL display on Direct3D 11; original Skia Ganesh draws through the
// OpenGL ES backend into the EGL pbuffer's default framebuffer, the way HWUI's
// SkiaOpenGLPipeline wraps a window surface's FBO 0. The pixels are compared
// with Skia's CPU raster of the same picture. No HWUI pipeline or window claim.
#include "gpu_egl.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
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
}
bool AndroDosCheckGpu() {
    char mode[8]{};const DWORD length=GetEnvironmentVariableA("ANDRODOS_GPU",mode,sizeof(mode));
    if(!length)return true;  // the CPU path (default): nothing to check
#define CHECK_GPU(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_GPU_FAILURE_LINE=%d\n",__LINE__);std::fflush(stderr);return false;}}while(false)
    const std::string requested(mode,length);
    CHECK_GPU(requested=="1" || requested=="warp");
    CHECK_GPU(AndroDosResourceIsContained());
    Egl egl;CHECK_GPU(load_egl(egl));
    bool warp=false;EGLDisplay display=open_display(egl,requested=="warp",warp);
    CHECK_GPU(display!=EGL_NO_DISPLAY);
    std::fprintf(stderr,"ANDRODOS_GPU_EGL=%s|%s|%s\n",warp?"d3d11-warp":"d3d11-hardware",text(egl.queryString(display,EGL_VENDOR)),text(egl.queryString(display,EGL_VERSION)));
    const auto adapter=adapter_of(egl,display);
    if(!adapter.empty())std::fprintf(stderr,"ANDRODOS_GPU_ADAPTER=%s\n",adapter.c_str());
    const EGLint config_attributes[]={EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_STENCIL_SIZE,8,
        EGL_SURFACE_TYPE,EGL_PBUFFER_BIT|EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_NONE};
    EGLConfig config=nullptr;EGLint configs=0;
    CHECK_GPU(egl.chooseConfig(display,config_attributes,&config,1,&configs) && configs==1);
    constexpr int kSize=256;
    const EGLint surface_attributes[]={EGL_WIDTH,kSize,EGL_HEIGHT,kSize,EGL_NONE};
    EGLSurface surface=egl.createPbufferSurface(display,config,surface_attributes);CHECK_GPU(surface!=EGL_NO_SURFACE);
    const EGLint context_attributes[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    EGLContext context=egl.createContext(display,config,EGL_NO_CONTEXT,context_attributes);CHECK_GPU(context!=EGL_NO_CONTEXT);
    CHECK_GPU(egl.makeCurrent(display,surface,surface,context));
    bool pixels_ok=false;
    {
        auto gl=GrGLMakeAssembledInterface(&egl,gl_proc);CHECK_GPU(gl);
        using GetString=const unsigned char* (*)(unsigned);
        auto get_string=reinterpret_cast<GetString>(gl_proc(&egl,"glGetString"));CHECK_GPU(get_string);
        std::fprintf(stderr,"ANDRODOS_GPU_RENDERER=%s\nANDRODOS_GPU_GL=%s|%s\n",reinterpret_cast<const char*>(get_string(0x1F01)),
            reinterpret_cast<const char*>(get_string(0x1F00)),reinterpret_cast<const char*>(get_string(0x1F02)));
        auto gr=GrDirectContexts::MakeGL(gl);CHECK_GPU(gr);
        // The pbuffer's default framebuffer, as HWUI wraps a window surface.
        const GrGLFramebufferInfo framebuffer{0,0x8058 /*GL_RGBA8*/};
        auto target=GrBackendRenderTargets::MakeGL(kSize,kSize,0,8,framebuffer);
        auto info=SkImageInfo::Make(kSize,kSize,kRGBA_8888_SkColorType,kPremul_SkAlphaType,SkColorSpace::MakeSRGB());
        auto gpu=SkSurfaces::WrapBackendRenderTarget(gr.get(),target,kBottomLeft_GrSurfaceOrigin,kRGBA_8888_SkColorType,SkColorSpace::MakeSRGB(),nullptr);
        CHECK_GPU(gpu);
        draw_scene(gpu->getCanvas());gr->flushAndSubmit(gpu.get(),GrSyncCpu::kYes);
        SkBitmap from_gpu;CHECK_GPU(from_gpu.tryAllocPixels(info) && gpu->readPixels(from_gpu,0,0));
        auto cpu=SkSurfaces::Raster(info);CHECK_GPU(cpu);draw_scene(cpu->getCanvas());
        SkBitmap from_cpu;CHECK_GPU(from_cpu.tryAllocPixels(info) && cpu->readPixels(from_cpu,0,0));
        // Raw GL readback of one solid pixel: the EGL surface itself holds the drawing.
        using ReadPixels=void (*)(int,int,int,int,unsigned,unsigned,void*);
        auto read_pixels=reinterpret_cast<ReadPixels>(gl_proc(&egl,"glReadPixels"));CHECK_GPU(read_pixels);
        using BindFramebuffer=void (*)(unsigned,unsigned);using PixelStore=void (*)(unsigned,int);
        auto bind_framebuffer=reinterpret_cast<BindFramebuffer>(gl_proc(&egl,"glBindFramebuffer"));
        auto pixel_store=reinterpret_cast<PixelStore>(gl_proc(&egl,"glPixelStorei"));CHECK_GPU(bind_framebuffer && pixel_store);
        bind_framebuffer(0x8D40 /*GL_FRAMEBUFFER*/,0);pixel_store(0x0D02 /*GL_PACK_ROW_LENGTH*/,0);pixel_store(0x0D05 /*GL_PACK_ALIGNMENT*/,4);
        unsigned char raw[4]{};read_pixels(40,kSize-1-20,1,1,0x1908,0x1401,raw);
        gr->resetContext();  // GL state changed outside Skia
        const bool raw_ok=raw[0]==200 && raw[1]==30 && raw[2]==40 && raw[3]==255;
        int identical=0,within2=0,over8=0,max_difference=0;
        for(int y=0;y<kSize;++y)for(int x=0;x<kSize;++x) {
            const auto a=*from_gpu.getAddr32(x,y),b=*from_cpu.getAddr32(x,y);int difference=0;
            for(int shift=0;shift<32;shift+=8)difference=std::max(difference,std::abs(static_cast<int>((a>>shift)&0xff)-static_cast<int>((b>>shift)&0xff)));
            max_difference=std::max(max_difference,difference);
            if(!difference)++identical;
            if(difference<=2)++within2;
            if(difference>8)++over8;
        }
        // Opaque interiors and the clear match exactly; translucent blends
        // (GPU blend unit versus CPU raster pipeline) within one level.
        auto difference_at=[&](int x,int y){const auto a=*from_gpu.getAddr32(x,y),b=*from_cpu.getAddr32(x,y);int d=0;
            for(int shift=0;shift<32;shift+=8)d=std::max(d,std::abs(static_cast<int>((a>>shift)&0xff)-static_cast<int>((b>>shift)&0xff)));return d;};
        const SkIPoint exact[]={{40,20},{20,20},{150,20},{250,5},{64,170},{180,170}},blended[]={{60,40},{100,45}};
        bool interiors=true;
        for(const auto& p:exact)interiors=interiors && difference_at(p.fX,p.fY)==0;
        for(const auto& p:blended)interiors=interiors && difference_at(p.fX,p.fY)<=1;
        const int total=kSize*kSize;
        std::fprintf(stderr,"ANDRODOS_GPU_COMPARE=pixels=%d identical=%d within2=%d over8=%d max=%d interiors=%d raw_gl=%d\n",
            total,identical,within2,over8,max_difference,interiors?1:0,raw_ok?1:0);
        // Tolerance: anti-aliased edges are rasterized differently by the GPU
        // (MSAA-free analytic coverage) and the CPU; at most 2% of the pixels
        // may differ by more than 8 levels, and 97% must be within 2.
        pixels_ok=raw_ok && interiors && within2*100>=total*97 && over8*100<=total*2;
        gpu.reset();gr->flushAndSubmit(GrSyncCpu::kYes);gr->releaseResourcesAndAbandonContext();
    }
    egl.makeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    egl.destroyContext(display,context);egl.destroySurface(display,surface);egl.terminate(display);egl.releaseThread();
    CHECK_GPU(pixels_ok);
    std::fputs("ANDRODOS_FRAMEWORK_GPU=ANGLE-EGL-D3D11-pbuffer-Skia-Ganesh-GL-pixels-match-CPU\n",stderr);std::fflush(stderr);
    // ANGLE stays loaded for the process (its D3D objects and threads).
    return true;
#undef CHECK_GPU
}
