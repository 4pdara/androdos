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
//   device-lost      HWUI's context and the presenter's are lost (ANGLE's
//                    GL_CHROMIUM_lose_context) at HWUI's second swap.
#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>
namespace androdos_gpu {
enum class Device{Cpu,Hardware,Warp,DefaultAdapter};
struct Choice {
    Device device=Device::Cpu;
    bool explicit_request=false;   // ANDRODOS_GPU=0|1|warp
    bool test_candidate=false;     // WARP standing in for a hardware adapter (self-check-fail)
    bool has_luid=false;LUID luid{};
    std::string adapter="none";    // description|vendor|device|feature level
    std::string skipped;           // adapters not eligible, and why
    std::string reason;
};
enum class TestFault{None,SelfCheckFail,DeviceLost};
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
