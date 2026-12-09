// SPDX-License-Identifier: Apache-2.0
// A5 milestone 2 (art/framework/GPU-HOST.md): the resource module's platform
// for HWUI's GL pipeline - ANativeWindow over the compositor's buffer queues
// (hwui_window.cpp) and EGL over ANGLE (hwui_egl.cpp).
#pragma once
#include <cstdint>
#include <string>
struct ANativeWindow;
struct AndroDosGpuFrame;
namespace androdos_hwui {
// hwui_window.cpp: windows made by ANativeWindow_fromSurface.
bool is_window(ANativeWindow*);
bool window_size(ANativeWindow*,int* width,int* height);  // the queue's buffer size
// render_us: HWUI's time from the start of the frame to its swap (-1 unknown);
// start_ns: when the UI thread began the frame (frame_clock.h, 0 unknown).
bool window_post(ANativeWindow*,const uint32_t* top_down_bgra,int width,int height,int64_t render_us,int64_t start_ns);
// A6 shared frames (gpu_frame.h): the frame as a shared texture; takes the
// caller's reference (released if the window refuses it).
bool window_post_gpu(ANativeWindow*,AndroDosGpuFrame* frame,int width,int height,int64_t render_us,int64_t start_ns);
// A6 frame stages: a RenderThread stage of the frame (framework_gpu.h).
void record_stage(int stage,int64_t nanoseconds);
bool on_render_thread();  // the calling thread is HWUI's RenderThread
// The device was lost (hwui_egl.cpp, RenderThread): the activity host draws
// every window in software from now on (HostActivityLauncher.gpuLost).
void notify_lost(const char* signal);
// hwui_egl.cpp: the EGL display, a context and a surface work (identity: the
// D3D11 device, adapter and GL renderer).
bool egl_check(std::string& identity);
void display_terminated();  // hwui_window.cpp: HWUI's EglManager released its display
}
