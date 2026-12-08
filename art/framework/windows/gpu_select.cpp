// SPDX-License-Identifier: Apache-2.0
// A5 milestone 3 (art/framework/GPU-HOST.md "Automatic selection"): the
// renderer an app process uses. See gpu_select.h for the switches.
//
// Automatic selection enumerates DXGI adapters inside the AppContainer (no
// capability is needed for it) and takes the first eligible one in DXGI order
// (adapter 0 drives the primary display, so on a laptop with two GPUs the
// windows are presented without a cross-adapter copy). Eligible: a hardware
// adapter (not DXGI_ADAPTER_FLAG_SOFTWARE, so not WARP or the Basic Render
// Driver, which D3D_DRIVER_TYPE_HARDWARE falls back to on a machine without a
// GPU driver; not remote), not on the deny list, on which Direct3D 11 creates
// a device of feature level 11_0 or higher. The caller (gpu_check.cpp) then
// runs the GPU self-check on exactly that adapter (ANGLE display by LUID) and
// commits the result.
#include "gpu_select.h"
#include <d3d11.h>
#include <dxgi.h>
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace androdos_gpu {
namespace {
// EGL_ANGLE_platform_angle(_d3d), EGL_ANGLE_platform_angle_d3d_luid (ANGLE's eglext_angle.h).
constexpr intptr_t kPlatformAngleType=0x3203,kPlatformAngleTypeD3D11=0x3208,kPlatformAngleDeviceType=0x3209,
    kDeviceTypeHardware=0x322A,kDeviceTypeWarp=0x320B,kLuidHigh=0x34A0,kLuidLow=0x34A1;
// {770aae78-f26f-4dba-a829-253c83d1b387}
constexpr GUID kIidDxgiFactory1={0x770aae78,0xf26f,0x4dba,{0xa8,0x29,0x25,0x3c,0x83,0xd1,0xb3,0x87}};
// Adapters never chosen automatically (vendor, device or 0 for every device).
// Microsoft's own adapters are software or virtual: the Basic Render Driver
// (WARP, 0x008c), the Basic Display Adapter, RemoteFX and Hyper-V virtual
// GPUs; drawing on them is CPU drawing with extra copies.
struct Denied{uint32_t vendor,device;const char* why;};
constexpr Denied kDenied[]={{0x1414,0,"deny-list-microsoft-software-or-virtual"}};
std::mutex lock;Choice committed;std::atomic<bool> is_committed{false},device_lost{false};
std::string variable(const char* name) {
    char value[32]{};const DWORD length=GetEnvironmentVariableA(name,value,sizeof(value));
    return length && length<sizeof(value)?std::string(value,length):std::string();
}
std::string describe(const DXGI_ADAPTER_DESC1& desc,unsigned feature_level) {
    char name[256]{};WideCharToMultiByte(CP_UTF8,0,desc.Description,-1,name,sizeof(name)-1,nullptr,nullptr);
    char line[384]{};
    if(feature_level)std::snprintf(line,sizeof(line),"%s|vendor=0x%04x|device=0x%04x|feature_level=0x%x",name,desc.VendorId,desc.DeviceId,feature_level);
    else std::snprintf(line,sizeof(line),"%s|vendor=0x%04x|device=0x%04x",name,desc.VendorId,desc.DeviceId);
    return line;
}
}

TestFault test_fault() {
    const auto value=variable("ANDRODOS_GPU_TEST");
    if(value=="self-check-fail")return TestFault::SelfCheckFail;
    if(value=="device-lost")return TestFault::DeviceLost;
    return TestFault::None;
}

Choice candidate() {
    Choice c;const auto mode=variable("ANDRODOS_GPU");
    if(mode=="0"){c.explicit_request=true;c.reason="forced-cpu";return c;}
    if(mode=="warp"){c.device=Device::Warp;c.explicit_request=true;c.reason="forced";return c;}
    if(mode=="1"){c.device=Device::DefaultAdapter;c.explicit_request=true;c.reason="forced";return c;}
    if(!mode.empty() && mode!="auto"){c.reason="unknown-switch";return c;}  // the engine forwards no other value
    HMODULE dxgi=LoadLibraryExW(L"dxgi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE d3d11=LoadLibraryExW(L"d3d11.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    using CreateFactory=HRESULT (WINAPI*)(const GUID&,void**);
    auto create_factory=dxgi?reinterpret_cast<CreateFactory>(GetProcAddress(dxgi,"CreateDXGIFactory1")):nullptr;
    auto create_device=d3d11?reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(GetProcAddress(d3d11,"D3D11CreateDevice")):nullptr;
    IDXGIFactory1* factory=nullptr;
    if(!create_factory || !create_device || FAILED(create_factory(kIidDxgiFactory1,reinterpret_cast<void**>(&factory))) || !factory) {
        c.reason="no-direct3d11";return c;
    }
    for(UINT index=0;index<64;++index) {
        IDXGIAdapter1* adapter=nullptr;
        if(factory->EnumAdapters1(index,&adapter)!=S_OK || !adapter)break;
        DXGI_ADAPTER_DESC1 desc{};std::string why;unsigned level=0;
        if(FAILED(adapter->GetDesc1(&desc)))why="no-description";
        else if(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)why="software";
        else if(desc.Flags&DXGI_ADAPTER_FLAG_REMOTE)why="remote";
        else for(const auto& denied:kDenied)if(desc.VendorId==denied.vendor && (!denied.device || desc.DeviceId==denied.device)){why=denied.why;break;}
        if(why.empty() && c.device==Device::Cpu) {
            // Feature level 11_0 or higher on this adapter (a device of its own,
            // released at once; ANGLE makes the one it draws with).
            const D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};
            D3D_FEATURE_LEVEL got{};ID3D11Device* device=nullptr;
            HRESULT result=create_device(adapter,D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,levels,2,D3D11_SDK_VERSION,&device,&got,nullptr);
            if(result==E_INVALIDARG)result=create_device(adapter,D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,levels+1,1,D3D11_SDK_VERSION,&device,&got,nullptr);
            if(FAILED(result) || !device)why="feature-level-below-11_0";
            else{level=static_cast<unsigned>(got);if(got<D3D_FEATURE_LEVEL_11_0)why="feature-level-below-11_0";}
            if(device)device->Release();
        }
        if(why.empty() && c.device==Device::Cpu) {
            c.device=Device::Hardware;c.has_luid=true;c.luid=desc.AdapterLuid;c.adapter=describe(desc,level);
        } else if(!why.empty()) {
            if(!c.skipped.empty())c.skipped+="; ";
            c.skipped+=describe(desc,0)+":"+why;
        }
        adapter->Release();
    }
    factory->Release();
    if(c.device==Device::Cpu) {
        c.reason=c.skipped.empty()?"no-adapter":"no-hardware-adapter";
        // Test only: where no hardware adapter exists (hosted CI), WARP stands
        // in as the candidate so that the self-check (made to fail) runs.
        if(test_fault()==TestFault::SelfCheckFail){c.device=Device::Warp;c.test_candidate=true;c.reason.clear();}
    }
    return c;
}

void commit(const Choice& choice) {
    std::lock_guard<std::mutex> hold(lock);
    if(is_committed.load())return;
    committed=choice;is_committed.store(true);
    const char* kind=choice.device==Device::Warp?"warp":choice.device==Device::Cpu?(choice.explicit_request && choice.reason!="forced-cpu"?"none":"cpu"):"hardware";
    std::string line="ANDRODOS_GPU_SELECT=";line+=kind;line+=" reason=";line+=choice.reason.empty()?"unspecified":choice.reason;
    if(choice.test_candidate)line+=" test=self-check-fail";
    if(!choice.skipped.empty()){line+=" skipped=[";line+=choice.skipped;line+="]";}
    line+=" adapter=";line+=choice.adapter;line+="\n";
    emit("%s",line.c_str());
}
const Choice& selected() {
    static const Choice cpu;
    return is_committed.load()?committed:cpu;
}
bool gpu_selected() {
    if(!is_committed.load())return false;
    const auto device=committed.device;return device==Device::Hardware || device==Device::Warp;
}
void platform_attributes(const Choice& choice,bool warp,std::vector<intptr_t>& out) {
    const bool use_warp=warp || choice.device==Device::Warp;
    out.insert(out.end(),{kPlatformAngleType,kPlatformAngleTypeD3D11,kPlatformAngleDeviceType,use_warp?kDeviceTypeWarp:kDeviceTypeHardware});
    if(!use_warp && choice.device==Device::Hardware && choice.has_luid)
        out.insert(out.end(),{kLuidHigh,static_cast<intptr_t>(choice.luid.HighPart),kLuidLow,static_cast<intptr_t>(choice.luid.LowPart)});
}
void emit(const char* format,...) {
    char line[1024];
    va_list args;va_start(args,format);
    const int length=std::vsnprintf(line,sizeof(line)-1,format,args);
    va_end(args);
    if(length<=0)return;
    size_t size=std::min<size_t>(static_cast<size_t>(length),sizeof(line)-2);
    if(line[size-1]!='\n')line[size++]='\n';
    std::fflush(stderr);
    DWORD written=0;WriteFile(GetStdHandle(STD_ERROR_HANDLE),line,static_cast<DWORD>(size),&written,nullptr);
}
bool mark_lost(const char* source,const char* signal) {
    bool expected=false;
    if(!device_lost.compare_exchange_strong(expected,true))return false;
    emit("ANDRODOS_GPU_LOST source=%s signal=%s action=cpu-drawing adapter=%s\n",source?source:"unknown",signal?signal:"unknown",selected().adapter.c_str());
    return true;
}
bool lost(){return device_lost.load();}
}

// The framework probe's question (framework_probe.cpp): does this process draw on the GPU?
extern "C" __declspec(dllexport) int AndroDosGpuSelected(){return androdos_gpu::gpu_selected() && !androdos_gpu::lost()?1:0;}
