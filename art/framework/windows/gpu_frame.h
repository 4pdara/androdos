// SPDX-License-Identifier: Apache-2.0
// A6 shared frames (art/framework/GPU-HOST.md "Shared frames"): a frame
// HWUI's RenderThread drew, handed to the compositor and the window presenter
// as a Direct3D 11 texture instead of pixels read back to the CPU.
//
// HWUI draws into a texture of its own (the window surface's pbuffer, made
// from a client buffer, so its contents are kept between frames as HWUI
// expects). At the swap the frame is copied on the GPU into a slot: a texture
// with a keyed mutex, shared (DXGI handle) with the presenter's device, which
// draws it into the window's swap chain. A slot is handed out again only once
// every reference to the frame in it is gone (the compositor's layer, the
// presenter's last frame of the window). The keyed mutex (key 0 on both
// sides) orders the GPU work of the two devices on it.
//
// Pixels of a shared frame reach the CPU only when something asks for them
// (the window manager's capture and readWindow, a window painted with GDI):
// the presenter thread copies the slot into a staging texture of its device.
#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
struct AndroDosGpuFrame {
    std::atomic<int> refs{1};
    HANDLE share=nullptr;      // the slot texture's DXGI shared handle
    uint64_t slot=0;           // the slot's identity (handles can be reused)
    int width=0,height=0;
    bool bottom_up=true;       // texture row 0 is the frame's bottom row (GL's origin)
    void (*recycle)(AndroDosGpuFrame*)=nullptr;  // the last reference is gone
    void* owner=nullptr;       // the slot (hwui_egl.cpp)
};
namespace androdos_gpu {
inline void frame_retain(AndroDosGpuFrame* frame){if(frame)frame->refs.fetch_add(1);}
inline void frame_release(AndroDosGpuFrame* frame){if(frame && frame->refs.fetch_sub(1)==1 && frame->recycle)frame->recycle(frame);}
// The presenter can draw shared frames (its display opens client-buffer
// textures, set when it started); HWUI shares frames only then.
inline std::atomic<int> presenter_takes_shared_frames{0};
// What reached the CPU, for the ANDRODOS_GPU_FRAMES line (process end).
enum ReadReason : int {kReadCapture=0,kReadWindow=1,kReadCompose=2,kReadReasons=3};
struct FrameCounts {
    std::atomic<uint64_t> shared{0},readback{0},fallback{0};  // HWUI's swaps by path; fallback: no slot or a failed copy
    std::atomic<uint64_t> reads[kReadReasons]{};               // shared frames read back, by reason
    std::atomic<uint64_t> presenter_readbacks{0};              // swap chain read back for readWindow (tests)
};
inline FrameCounts& frame_counts(){static FrameCounts counts;return counts;}
}
