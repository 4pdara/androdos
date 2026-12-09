// SPDX-License-Identifier: Apache-2.0
// A5 milestone 3 (art/framework/GPU-HOST.md "Automatic selection"): which
// renderer this app process uses, decided once inside the AppContainer when
// the resource module registers (gpu_check.cpp), and read by every GPU part
// of the module (the self-check, the window presenter, HWUI's EGL).
//
// ANDRODOS_GPU (forwarded by the engine only with the exact values below):
//   unset or auto  automatic: the first hardware Direct3D 11 adapter (DXGI
//                  order: the adapter of the primary display first) with
//                  feature level 11_0 or higher that is not WARP, not a
//                  software or remote adapter and not on the deny list; it
//                  is used only after the GPU self-check passes on it, and
//                  every failure selects CPU drawing;
//   0              CPU drawing;
//   1              the default hardware adapter, WARP if it cannot start
//                  (milestone 1 and 2 test switch; a failure fails the run);
//   warp           D3D11 WARP (the tests' switch; a failure fails the run).
// ANDRODOS_GPU_TEST (tests only; can only take the GPU away):
//   self-check-fail  the self-check's reference picture is altered so its
//                    comparison fails; where no hardware adapter exists
//                    (CI), WARP is the candidate so that the check runs;
//   luid-candidate   where no hardware adapter exists (CI), the Microsoft
//                    Basic Render Driver is the candidate by its LUID with
//                    the hardware device type: the same display request as
//                    an automatic hardware choice (the owner's Intel Iris Xe
//                    path). The self-check runs unchanged; the process then
//                    draws on the CPU whatever its outcome (a software
//                    adapter is never used automatically);
//   device-lost      HWUI's context and the presenter's are lost (ANGLE's
//                    GL_CHROMIUM_lose_context) at HWUI's second swap;
//   concurrent-contexts  with ANDRODOS_GPU=warp|1, after the self-check:
//                    Skia's processor pool from four threads at once, then
//                    three GrContexts on three threads drawing at once (as
//                    HWUI's RenderThread and the window presenter do), each
//                    compared with the CPU raster (gpu_check.cpp). A failure
//                    fails the self-check, so the GPU is not used.
#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>
namespace androdos_gpu {
// EGL_ANGLE_platform_angle, EGL_ANGLE_platform_angle_d3d and
// EGL_ANGLE_platform_angle_d3d_luid: the values of ANGLE's
// include/EGL/eglext_angle.h at the pinned commit (angle-inputs.lock.json);
// scripts/framework-windows-tests.py compares them with the built ANGLE's
// header. The hardware device type is 0x320A. Until the owner's run on an
// Intel Iris Xe (2026-12-08) it was written 0x322A here: ANGLE's
// eglGetPlatformDisplayEXT rejects that value (EGL_BAD_ATTRIBUTE, "Invalid
// value for EGL_PLATFORM_ANGLE_DEVICE_TYPE_ANGLE attrib"), so no hardware
// display ever opened. CI never asked for one (WARP is 0x320B).
inline constexpr intptr_t kAnglePlatform=0x3202,kAnglePlatformType=0x3203,kAnglePlatformTypeD3D11=0x3208,
    kAngleDeviceType=0x3209,kAngleDeviceTypeHardware=0x320A,kAngleDeviceTypeWarp=0x320B,
    kAngleLuidHigh=0x34A0,kAngleLuidLow=0x34A1;
enum class Device{Cpu,Hardware,Warp,DefaultAdapter};
struct Choice {
    Device device=Device::Cpu;
    bool explicit_request=false;   // ANDRODOS_GPU=0|1|warp
    bool test_candidate=false;     // a software adapter standing in for a hardware one (tests)
    std::string test;              // the ANDRODOS_GPU_TEST value behind a test candidate
    // The adapter by its LUID (Hardware). has_luid is cleared when ANGLE's
    // display opened only without it (its default hardware adapter), so that
    // the presenter and HWUI ask for the display that worked.
    bool has_luid=false;LUID luid{};
    std::string attempt;           // the display request that worked: luid, default-hardware, warp
    std::string adapter="none";    // description|vendor|device|feature level
    std::string skipped;           // adapters not eligible, and why
    std::string reason;
};
enum class TestFault{None,SelfCheckFail,DeviceLost,LuidCandidate,ConcurrentContexts};
TestFault test_fault();
// The candidate (reads the environment, enumerates DXGI adapters): Cpu when
// none is eligible or CPU drawing was asked for, with the reason.
Choice candidate();
// The final choice, printed once as
//   ANDRODOS_GPU_SELECT=hardware|warp|cpu reason=... adapter=...
// (none instead of cpu when an explicit request failed: the run then fails).
void commit(const Choice&);
const Choice& selected();          // Cpu until committed
bool gpu_selected();               // hardware or WARP drawing in this process
// ANGLE platform display attributes (EGL_PLATFORM_ANGLE_ANGLE) for a choice,
// D3D11, the adapter by LUID for Hardware; `warp` picks WARP for
// DefaultAdapter's second attempt. Appended to out without EGL_NONE.
void platform_attributes(const Choice&,bool warp,std::vector<intptr_t>& out);
// The same request without a LUID: ANGLE's default hardware adapter (the
// first that is not Microsoft's), the fallback when the LUID request fails.
void default_hardware_attributes(std::vector<intptr_t>& out);
// An attribute list by name, for diagnostics:
// EGL_PLATFORM_ANGLE_TYPE_ANGLE=EGL_PLATFORM_ANGLE_TYPE_D3D11_ANGLE,...
std::string attribute_names(const std::vector<intptr_t>& list);
std::string luid_text(const LUID&);
// Device loss (any thread): logged once with what reported it; true the first time.
bool mark_lost(const char* source,const char* signal);
// One diagnostic line written with a single write to stderr, so that lines
// from the RenderThread, the presenter and Java's System.err never interleave.
void emit(const char* format,...);
bool lost();
// gpu_present.cpp, test only (device-lost): the presenter's context is lost too.
void presenter_lose_for_test();
// gpu_present.cpp: HWUI found the device lost; the presenter releases its surfaces.
void presenter_device_lost();
}
