// SPDX-License-Identifier: Apache-2.0
// A5 GPU presentation bridge (art/framework/GPU-HOST.md): the resource module's
// window presenter (art/framework/windows/gpu_present.cpp), handed to the
// compositor (framework_surface.cpp) when ANDRODOS_GPU is set.
#pragma once
#include <windows.h>
#include <cstdint>
struct AndroDosGpuWindow;
struct AndroDosGpuBridge{AndroDosGpuWindow* (*create)(HWND);int (*present)(AndroDosGpuWindow*,const uint32_t*,int,int,int);
    void (*repaint)(AndroDosGpuWindow*);uint64_t (*presented)(AndroDosGpuWindow*);void (*destroy)(AndroDosGpuWindow*);void (*shutdown)();
    int (*readback)(AndroDosGpuWindow*,uint32_t*,int,int);};
void AndroDosSetGpuBridge(const AndroDosGpuBridge*);
