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
struct AndroDosGpuBridge{AndroDosGpuWindow* (*create)(HWND);int (*present)(AndroDosGpuWindow*,const uint32_t*,int,int,int);
    void (*repaint)(AndroDosGpuWindow*);uint64_t (*presented)(AndroDosGpuWindow*);void (*destroy)(AndroDosGpuWindow*);void (*shutdown)();
    int (*readback)(AndroDosGpuWindow*,uint32_t*,int,int);
    int (*lost)();  // A5 milestone 3: the presenter lost its device; windows are painted with GDI
    // A6: present with the frame's start (0: a repaint, not timed), and where
    // the presenter records its stages.
    int (*present_frame)(AndroDosGpuWindow*,const uint32_t*,int,int,int,int64_t frame_start_ns);
    void (*set_stage_sink)(AndroDosStageSink);};
void AndroDosSetGpuBridge(const AndroDosGpuBridge*);
// A5 milestone 2: the compositor side of HWUI's ANativeWindow (the resource
// module's hwui_window.cpp), handed to the resource module. A reference names
// the buffer queue (BLASTBufferQueue) behind one android.view.Surface; frames
// HWUI's RenderThread finished are queued to it as unlockCanvasAndPost queues
// software frames (same sync and pending-transaction rules).
struct AndroDosNativeWindowBridge{
    void* (*acquire)(JNIEnv*,jobject surface);   // null if the Surface has no queue
    void (*release)(void*);
    int (*size)(void*,int* width,int* height);   // the queue's buffer size; 0 if abandoned
    uint64_t (*next_frame)(void*);               // number the next queued frame gets
    // RenderThread (VM-attached); render_us: HWUI's time for the frame, -1 unknown.
    int (*post)(void*,const uint32_t* top_down_bgra,int width,int height,int64_t render_us);
    // A6 frame stages: post with the frame's start (frame_clock.h), and a
    // stage measured by the resource module (HWUI's EGL).
    int (*post_frame)(void*,const uint32_t* top_down_bgra,int width,int height,int64_t render_us,int64_t frame_start_ns);
    void (*stage)(int stage,int64_t nanoseconds);
};
const AndroDosNativeWindowBridge* AndroDosNativeWindowBridgeGet();
// Set once the resource module registered HWUI's HardwareRenderer natives
// (HostCompositor.hardwareRenderer: the activity host enables ThreadedRenderer).
void AndroDosSetHardwareRendererInstalled(bool);
bool AndroDosHardwareRendererInstalled();
// A5 milestone 3: frames each renderer posted and their render times, one line
// (ANDRODOS_FRAME_STATS) once the app's windows are gone.
void AndroDosPrintFrameStats();
