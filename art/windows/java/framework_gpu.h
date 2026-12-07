// SPDX-License-Identifier: Apache-2.0
// A5 GPU presentation bridge (art/framework/GPU-HOST.md): the resource module's
// window presenter (art/framework/windows/gpu_present.cpp), handed to the
// compositor (framework_surface.cpp) when ANDRODOS_GPU is set.
#pragma once
#include <windows.h>
#include <jni.h>
#include <cstdint>
struct AndroDosGpuWindow;
struct AndroDosGpuBridge{AndroDosGpuWindow* (*create)(HWND);int (*present)(AndroDosGpuWindow*,const uint32_t*,int,int,int);
    void (*repaint)(AndroDosGpuWindow*);uint64_t (*presented)(AndroDosGpuWindow*);void (*destroy)(AndroDosGpuWindow*);void (*shutdown)();
    int (*readback)(AndroDosGpuWindow*,uint32_t*,int,int);};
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
    int (*post)(void*,const uint32_t* top_down_bgra,int width,int height);  // RenderThread (VM-attached)
};
const AndroDosNativeWindowBridge* AndroDosNativeWindowBridgeGet();
// Set once the resource module registered HWUI's HardwareRenderer natives
// (HostCompositor.hardwareRenderer: the activity host enables ThreadedRenderer).
void AndroDosSetHardwareRendererInstalled(bool);
bool AndroDosHardwareRendererInstalled();
