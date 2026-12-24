// SPDX-License-Identifier: Apache-2.0
// A5 GPU presentation bridge (art/framework/GPU-HOST.md): the resource module's
// window presenter (art/framework/windows/gpu_present.cpp), handed to the
// compositor (framework_surface.cpp) when the process draws on the GPU (the
// resource module's selection, AndroDosGpuSelected).
#pragma once
#include <windows.h>
#include <jni.h>
#include <cstdint>
struct AndroDosGpuWindow;
// A6 frame stages (art/framework/GPU-HOST.md "Frame stages"): the stages of one
// frame, the same in both renderers, each recorded by the module that
// measures it, on the clock of frame_clock.h (CLOCK_MONOTONIC, nanoseconds).
// A stage a renderer does not have stays empty for it (software frames have
// no RenderThread sync, draw, flush or swap).
enum AndroDosFrameStage : int {
    AndroDosStageUi,              // UI thread: View.draw recording (HWUI) or drawing (software Canvas)
    AndroDosStageSync,            // RenderThread: render tree sync
    AndroDosStageDraw,            // RenderThread: Skia's drawing of the frame (renderFrame)
    AndroDosStageFlush,           // RenderThread: Skia's flush and submit to ANGLE
    AndroDosStageSwap,            // RenderThread: eglSwapBuffers, until the frame is queued
    AndroDosStageReadback,        // inside the swap: GPU to CPU readback of the frame
    AndroDosStagePost,            // the frame queued and committed to its layer (copy, transaction)
    AndroDosStageCompose,         // window thread: children composited, frame handed to the presenter
    AndroDosStagePresentWait,     // presenter thread: queued until the presenter takes it
    AndroDosStagePresent,         // presenter thread (GPU) or GDI paint: until presented (swap returned)
    AndroDosStagePresentReadback, // presenter thread: GPU to CPU readback of the presented frame
    AndroDosStageDisplay,         // presented until the desktop's next vertical blank (DWM timing)
    AndroDosStageTotal,           // the frame's start (UI thread) until presented
    AndroDosStageToScreen,        // the frame's start until the vertical blank that shows it
    AndroDosStageCount};
using AndroDosStageSink=void (*)(int stage,int64_t nanoseconds);
// A6 shared frames (art/framework/GPU-HOST.md "Shared frames"): a frame HWUI
// drew, held as a Direct3D 11 texture shared with the presenter (the resource
// module's gpu_frame.h); its pixels reach the CPU only when asked for.
struct AndroDosGpuFrame;
enum AndroDosFrameRead : int {AndroDosReadCapture=0,AndroDosReadWindow=1,AndroDosReadCompose=2};
// One layer of a window's presentation, bottom first: a shared frame or
// pixels (top-down 32-bit BGRA, premultiplied), at x,y of the window's
// client area; dim_behind dims what is below it by dim first. A window's own
// layers (a SurfaceView's) are drawn as SurfaceFlinger draws them: scaled
// into dst_left,dst_top,dst_width,dst_height when dst_width>0 (nearest
// sample), clipped to clip_left..clip_bottom when clip_set, with alpha; a
// colour layer (has_color, no frame or pixels) fills its clip with color
// (opaque RGB) times alpha.
struct AndroDosGpuLayer{AndroDosGpuFrame* frame;const uint32_t* pixels;int width,height,x,y;int dim_behind;float dim;
    float dst_left=0,dst_top=0,dst_width=0,dst_height=0;
    int clip_set=0;float clip_left=0,clip_top=0,clip_right=0,clip_bottom=0;
    float alpha=1;int has_color=0;uint32_t color=0;};
struct AndroDosGpuBridge{AndroDosGpuWindow* (*create)(HWND);int (*present)(AndroDosGpuWindow*,const uint32_t*,int,int,int);
    void (*repaint)(AndroDosGpuWindow*);uint64_t (*presented)(AndroDosGpuWindow*);void (*destroy)(AndroDosGpuWindow*);void (*shutdown)();
    int (*readback)(AndroDosGpuWindow*,uint32_t*,int,int);
    int (*lost)();  // A5 milestone 3: the presenter lost its device; windows are painted with GDI
    // A6: present with the frame's start (0: a repaint, not timed), and where
    // the presenter records its stages.
    int (*present_frame)(AndroDosGpuWindow*,const uint32_t*,int,int,int,int64_t frame_start_ns);
    void (*set_stage_sink)(AndroDosStageSink);
    // A6 shared frames: present layers composited by the presenter on a white
    // canvas of the given size (shared frames are retained, pixels copied);
    // a canvas of another size than the window's client area is fitted into
    // it, one scale for both directions, black beside it;
    // read a shared frame's pixels (any thread; 0 if it cannot be read);
    // release a reference; and read the swap chain back at each present
    // while asked to (readWindow's check of what the GPU drew).
    int (*present_layers)(AndroDosGpuWindow*,const AndroDosGpuLayer*,int count,int canvas_width,int canvas_height,int64_t frame_start_ns);
    int (*frame_read)(AndroDosGpuFrame*,uint32_t* top_down_bgra,int width,int height,int reason);
    void (*frame_release)(AndroDosGpuFrame*);
    void (*want_readback)(AndroDosGpuWindow*,int on);
    // A6: the GPU path's own report (shader time, shader cache, frame paths),
    // printed with ANDRODOS_FRAME_STATS.
    void (*report)();
    // Window thread: waits until the presenter did what is queued so far, at
    // most the given milliseconds (0: it did not).
    int (*wait_presented)(AndroDosGpuWindow*,int milliseconds);};
void AndroDosSetGpuBridge(const AndroDosGpuBridge*);
// A5 milestone 2: the compositor side of HWUI's ANativeWindow (the resource
// module's hwui_window.cpp), handed to the resource module. A reference names
// the buffer queue (BLASTBufferQueue) behind one android.view.Surface; frames
// HWUI's RenderThread finished are queued to it as unlockCanvasAndPost queues
// software frames (same sync and pending-transaction rules).
// ImageReader (art/framework/CAMERA-HOST.md): who takes a queue's pictures.
// picture: top-down BGRA, premultiplied, valid during the call, on the
// producer's thread; 0 if it was not taken. release: the queue is gone.
struct AndroDosImageSink {
    int (*picture)(void* context,JNIEnv*,const uint32_t* pixels,int width,int height,int64_t time_ns);
    void (*release)(void* context);
};
struct AndroDosNativeWindowBridge{
    void* (*acquire)(JNIEnv*,jobject surface);   // null if the Surface has no queue
    void (*release)(void*);
    int (*size)(void*,int* width,int* height);   // the queue's buffer size; 0 if abandoned
    uint64_t (*next_frame)(void*);               // number the next queued frame gets
    // RenderThread (VM-attached); render_us: HWUI's time for the frame, -1 unknown,
    // -2 a media producer's picture (a codec's output Surface; counted apart).
    int (*post)(void*,const uint32_t* top_down_bgra,int width,int height,int64_t render_us);
    // A6 frame stages: post with the frame's start (frame_clock.h), and a
    // stage measured by the resource module (HWUI's EGL).
    int (*post_frame)(void*,const uint32_t* top_down_bgra,int width,int height,int64_t render_us,int64_t frame_start_ns);
    void (*stage)(int stage,int64_t nanoseconds);
    // A6 shared frames: post a shared frame (takes the reference; released
    // if the queue refuses it).
    int (*post_gpu)(void*,AndroDosGpuFrame* frame,int width,int height,int64_t render_us,int64_t frame_start_ns);
    // SurfaceTexture (GPU-HOST.md, "TextureView and SurfaceTexture"): a queue
    // whose frames the app takes itself instead of a window's layer.
    void* (*retain)(void*);                      // another reference to the same queue
    void* (*texture_create)(JNIEnv*,jobject weak_surface_texture);  // null with a Java exception
    void (*texture_size)(void*,int width,int height);   // setDefaultBufferSize
    void (*texture_abandon)(void*);
    int (*texture_abandoned)(void*);
    // The newest frame if its number is above after (else null): top-down BGRA,
    // premultiplied, valid until texture_frame_release (any thread).
    void* (*texture_frame)(void*,uint64_t after,uint64_t* number,const uint32_t** pixels,int* width,int* height,int64_t* time_ns);
    void (*texture_frame_release)(void* frame);
    int (*same_queue)(void*,void*);              // whether two references are to one queue
    // ImageReader (image_reader.cpp): a queue whose frames go to the sink, which
    // is the queue's from here on (null if none could be made: it is not);
    // a Java Surface over a queue; and the sink's context of such a queue,
    // valid while the queue is referred to (null for any other queue).
    void* (*image_create)(const AndroDosImageSink*,void* context,int width,int height,int format);
    jobject (*queue_surface)(JNIEnv*,void*);
    void* (*image_context)(void*);
    // What a camera asks about a queue: its format, a number of its own, and
    // whether its frames go to a window (0), a SurfaceTexture (1) or a reader (2).
    int (*facts)(void*,int* format,int* kind,uint64_t* id);
    // A number of the Surface object a reference was taken from (0: from a
    // queue alone). Android's ANativeWindow is that object.
    uint64_t (*surface_id)(void*);
};
const AndroDosNativeWindowBridge* AndroDosNativeWindowBridgeGet();
// Set once the resource module registered HWUI's HardwareRenderer natives
// (HostCompositor.hardwareRenderer: the activity host enables ThreadedRenderer).
void AndroDosSetHardwareRendererInstalled(bool);
bool AndroDosHardwareRendererInstalled();
// A5 milestone 3: frames each renderer posted and their render times, one line
// (ANDRODOS_FRAME_STATS) once the app's windows are gone.
void AndroDosPrintFrameStats();
