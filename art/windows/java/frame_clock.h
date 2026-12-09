// SPDX-License-Identifier: Apache-2.0
// A6 frame stages (art/framework/GPU-HOST.md "Frame stages"): the one clock
// every stage of a frame is measured on, in the engine's compositor and in
// the resource module alike: the C runtime's CLOCK_MONOTONIC in nanoseconds,
// which System.nanoTime, SystemClock.uptime and HWUI's systemTime read too
// (resource_timers.cpp), so HWUI's FrameInfo times compare with ours. It is
// QueryPerformanceCounter, converted as the C runtime converts it.
//
// The desktop's composition timing (DwmGetCompositionTimingInfo, loaded from
// System32 when first used) gives the vertical blank after which a presented
// frame is on the screen; where the desktop does not report it (no
// composition, a session without a display) the stage stays empty.
#pragma once
#include <windows.h>
#include <time.h>
#include <atomic>
#include <cstdint>
#include <cstring>
namespace androdos_frame {
inline int64_t now_ns() {
    timespec now{};clock_gettime(CLOCK_MONOTONIC,&now);
    return static_cast<int64_t>(now.tv_sec)*INT64_C(1000000000)+now.tv_nsec;
}
// A QueryPerformanceCounter value on the same scale (as the C runtime's
// clock_gettime converts it).
inline int64_t qpc_ns(int64_t ticks) {
    static const int64_t frequency=[]{LARGE_INTEGER value{};QueryPerformanceFrequency(&value);return value.QuadPart>0?value.QuadPart:1;}();
    return (ticks/frequency)*INT64_C(1000000000)+((ticks%frequency)*INT64_C(1000000000)+frequency/2)/frequency;
}
// DWM_TIMING_INFO (dwmapi.h, packed to 1 byte): the fields up to qpcCompose
// are what is read; the structure is passed whole, with its documented size.
#pragma pack(push,1)
struct DwmTimingInfo {
    UINT32 cbSize;UINT32 rateRefreshNumerator,rateRefreshDenominator;ULONGLONG qpcRefreshPeriod;
    UINT32 rateComposeNumerator,rateComposeDenominator;ULONGLONG qpcVBlank;ULONGLONG cRefresh;UINT cDXRefresh;
    ULONGLONG qpcCompose;ULONGLONG cFrame;UINT cDXPresent;ULONGLONG cRefreshFrame;ULONGLONG cFrameSubmitted;
    UINT cDXPresentSubmitted;ULONGLONG cFrameConfirmed;UINT cDXPresentConfirmed;ULONGLONG cRefreshConfirmed;
    UINT cDXRefreshConfirmed;ULONGLONG cFramesLate;UINT cFramesOutstanding;ULONGLONG cFrameDisplayed;ULONGLONG qpcFrameDisplayed;
    ULONGLONG cRefreshFrameDisplayed;ULONGLONG cFrameComplete;ULONGLONG qpcFrameComplete;ULONGLONG cFramePending;
    ULONGLONG qpcFramePending;ULONGLONG cFramesDisplayed;ULONGLONG cFramesComplete;ULONGLONG cFramesPending;
    ULONGLONG cFramesAvailable;ULONGLONG cFramesDropped;ULONGLONG cFramesMissed;ULONGLONG cRefreshNextDisplayed;
    ULONGLONG cRefreshNextPresented;ULONGLONG cRefreshesDisplayed;ULONGLONG cRefreshesPresented;ULONGLONG cRefreshStarted;
    ULONGLONG cPixelsReceived;ULONGLONG cPixelsDrawn;ULONGLONG cBuffersEmpty;
};
#pragma pack(pop)
// The first vertical blank of the desktop at or after `after_ns`, or 0 when
// the desktop does not report its timing.
inline int64_t next_vblank_ns(int64_t after_ns) {
    using Timing=HRESULT (WINAPI*)(HWND,DwmTimingInfo*);
    static std::atomic<int> state{0};static Timing timing=nullptr;  // 0 unknown, 1 loaded, 2 unavailable
    if(state.load()==0) {
        HMODULE dwm=LoadLibraryExW(L"dwmapi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        timing=dwm?reinterpret_cast<Timing>(GetProcAddress(dwm,"DwmGetCompositionTimingInfo")):nullptr;
        state.store(timing?1:2);
    }
    if(state.load()!=1)return 0;
    DwmTimingInfo info;std::memset(&info,0,sizeof(info));info.cbSize=sizeof(info);
    if(FAILED(timing(nullptr,&info)) || !info.qpcRefreshPeriod || !info.qpcVBlank)return 0;
    const int64_t period=qpc_ns(static_cast<int64_t>(info.qpcRefreshPeriod)),vblank=qpc_ns(static_cast<int64_t>(info.qpcVBlank));
    if(period<=0 || period>INT64_C(1000000000))return 0;
    if(after_ns<=vblank)return vblank;
    return vblank+((after_ns-vblank+period-1)/period)*period;
}
}
