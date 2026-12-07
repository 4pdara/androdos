// SPDX-License-Identifier: Apache-2.0
// A5 milestone 2 (art/framework/GPU-HOST.md): the resource module's platform
// for HWUI's GL pipeline - ANativeWindow over the compositor's buffer queues
// (hwui_window.cpp) and EGL over ANGLE (hwui_egl.cpp).
#pragma once
#include <cstdint>
#include <string>
struct ANativeWindow;
namespace androdos_hwui {
// hwui_window.cpp: windows made by ANativeWindow_fromSurface.
bool is_window(ANativeWindow*);
bool window_size(ANativeWindow*,int* width,int* height);  // the queue's buffer size
bool window_post(ANativeWindow*,const uint32_t* top_down_bgra,int width,int height);
bool on_render_thread();  // the calling thread is HWUI's RenderThread
// hwui_egl.cpp: the EGL display, a context and a surface work (identity: the
// D3D11 device, adapter and GL renderer).
bool egl_check(std::string& identity);
void display_terminated();  // hwui_window.cpp: HWUI's EglManager released its display
}
