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
    if(value=="luid-candidate")return TestFault::LuidCandidate;
    if(value=="concurrent-contexts")return TestFault::ConcurrentContexts;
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
    if(!dxgi || !d3d11)emit("ANDRODOS_GPU_LOAD_ERROR=%s %lu",!dxgi?"dxgi":"d3d11",GetLastError());
    using CreateFactory=HRESULT (WINAPI*)(const GUID&,void**);
    auto create_factory=dxgi?reinterpret_cast<CreateFactory>(GetProcAddress(dxgi,"CreateDXGIFactory1")):nullptr;
    auto create_device=d3d11?reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(GetProcAddress(d3d11,"D3D11CreateDevice")):nullptr;
    IDXGIFactory1* factory=nullptr;
    if(!create_factory || !create_device || FAILED(create_factory(kIidDxgiFactory1,reinterpret_cast<void**>(&factory))) || !factory) {
        c.reason="no-direct3d11";return c;
    }
    // Tests only (luid-candidate): the Basic Render Driver's LUID.
    bool basic_render=false;LUID basic_render_luid{};std::string basic_render_name;
    for(UINT index=0;index<64;++index) {
        IDXGIAdapter1* adapter=nullptr;
        if(factory->EnumAdapters1(index,&adapter)!=S_OK || !adapter)break;
        DXGI_ADAPTER_DESC1 desc{};std::string why;unsigned level=0;
        if(FAILED(adapter->GetDesc1(&desc)))why="no-description";
        else if(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)why="software";
        else if(desc.Flags&DXGI_ADAPTER_FLAG_REMOTE)why="remote";
        else for(const auto& denied:kDenied)if(desc.VendorId==denied.vendor && (!denied.device || desc.DeviceId==denied.device)){why=denied.why;break;}
        if(!basic_render && desc.VendorId==0x1414 && desc.DeviceId==0x008c){basic_render=true;basic_render_luid=desc.AdapterLuid;basic_render_name=describe(desc,0);}
        if(why.empty() && c.device==Device::Cpu) {
            // Feature level 11_0 or higher on this adapter (a device of its own,
            // released at once; ANGLE makes the one it draws with). This runs
            // inside the AppContainer, as ANGLE's device creation does.
            const D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};
            D3D_FEATURE_LEVEL got{};ID3D11Device* device=nullptr;
            HRESULT result=create_device(adapter,D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,levels,2,D3D11_SDK_VERSION,&device,&got,nullptr);
            if(result==E_INVALIDARG)result=create_device(adapter,D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,levels+1,1,D3D11_SDK_VERSION,&device,&got,nullptr);
            if(FAILED(result) || !device) {
                char failed[48]{};std::snprintf(failed,sizeof(failed),"d3d11-device-failed-0x%08lx",static_cast<unsigned long>(result));why=failed;
            } else{level=static_cast<unsigned>(got);if(got<D3D_FEATURE_LEVEL_11_0)why="feature-level-below-11_0";}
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
        // Tests only: where no hardware adapter exists (hosted CI), a software
        // adapter stands in as the candidate so that the self-check runs:
        // WARP to be failed (self-check-fail), or the Basic Render Driver by
        // its LUID with the hardware device type (luid-candidate).
        const auto fault=test_fault();
        if(fault==TestFault::SelfCheckFail){c.device=Device::Warp;c.test_candidate=true;c.test="self-check-fail";c.reason.clear();}
        if(fault==TestFault::LuidCandidate && basic_render) {
            c.device=Device::Hardware;c.test_candidate=true;c.test="luid-candidate";c.has_luid=true;c.luid=basic_render_luid;
            c.adapter=basic_render_name;c.reason.clear();
        }
    }
    return c;
}

void commit(const Choice& choice) {
    std::lock_guard<std::mutex> hold(lock);
    if(is_committed.load())return;
    committed=choice;is_committed.store(true);
    const char* kind=choice.device==Device::Warp?"warp":choice.device==Device::Cpu?(choice.explicit_request && choice.reason!="forced-cpu"?"none":"cpu"):"hardware";
    std::string line="ANDRODOS_GPU_SELECT=";line+=kind;line+=" reason=";line+=choice.reason.empty()?"unspecified":choice.reason;
    if(choice.test_candidate){line+=" test=";line+=choice.test;}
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
    out.insert(out.end(),{kAnglePlatformType,kAnglePlatformTypeD3D11,kAngleDeviceType,use_warp?kAngleDeviceTypeWarp:kAngleDeviceTypeHardware});
    // The LUID as ANGLE compares it (Renderer11::initializeDXGIAdapter):
    // HighPart as a signed long, LowPart as an unsigned long. Through
    // eglGetPlatformDisplayEXT each value travels as an EGLint and is widened
    // with its sign; ANGLE narrows it back to 32 bits, so every LUID survives.
    if(!use_warp && choice.device==Device::Hardware && choice.has_luid)
        out.insert(out.end(),{kAngleLuidHigh,static_cast<intptr_t>(choice.luid.HighPart),kAngleLuidLow,static_cast<intptr_t>(choice.luid.LowPart)});
}
void default_hardware_attributes(std::vector<intptr_t>& out) {
    out.insert(out.end(),{kAnglePlatformType,kAnglePlatformTypeD3D11,kAngleDeviceType,kAngleDeviceTypeHardware});
}
std::string attribute_names(const std::vector<intptr_t>& list) {
    auto name=[](intptr_t value)->std::string {
        switch(value) {
            case kAnglePlatformType:return "EGL_PLATFORM_ANGLE_TYPE_ANGLE";
            case kAnglePlatformTypeD3D11:return "EGL_PLATFORM_ANGLE_TYPE_D3D11_ANGLE";
            case kAngleDeviceType:return "EGL_PLATFORM_ANGLE_DEVICE_TYPE_ANGLE";
            case kAngleDeviceTypeHardware:return "EGL_PLATFORM_ANGLE_DEVICE_TYPE_HARDWARE_ANGLE";
            case kAngleDeviceTypeWarp:return "EGL_PLATFORM_ANGLE_DEVICE_TYPE_D3D_WARP_ANGLE";
            case kAngleLuidHigh:return "EGL_PLATFORM_ANGLE_D3D_LUID_HIGH_ANGLE";
            case kAngleLuidLow:return "EGL_PLATFORM_ANGLE_D3D_LUID_LOW_ANGLE";
            default:{char hex[24]{};std::snprintf(hex,sizeof(hex),"0x%llx",static_cast<unsigned long long>(value));return hex;}
        }
    };
    std::string text;
    for(size_t i=0;i+1<list.size();i+=2) {
        if(!text.empty())text+=',';
        text+=name(list[i]);text+='=';
        if(list[i]==kAngleLuidHigh || list[i]==kAngleLuidLow) {
            char hex[24]{};std::snprintf(hex,sizeof(hex),"0x%08lx",static_cast<unsigned long>(list[i+1]&0xffffffff));text+=hex;
        } else text+=name(list[i+1]);
    }
    return text;
}
std::string luid_text(const LUID& luid) {
    char text[32]{};std::snprintf(text,sizeof(text),"0x%08lx:0x%08lx",static_cast<unsigned long>(luid.HighPart),static_cast<unsigned long>(luid.LowPart));
    return text;
}
void emit(const char* format,...) {
    char line[1024];
    va_list args;va_start(args,format);
    const int length=std::vsnprintf(line,sizeof(line)-1,format,args);
    va_end(args);
    if(length<=0)return;
    size_t size=std::min<size_t>(static_cast<size_t>(length),sizeof(line)-2);
    if(line[size-1]!='\n')line[size++]='\n';
    _lock_file(stderr);  // the line whole, as every other standard-error writer's (os_bootstrap.cpp)
    std::fflush(stderr);
    DWORD written=0;WriteFile(GetStdHandle(STD_ERROR_HANDLE),line,static_cast<DWORD>(size),&written,nullptr);
    _unlock_file(stderr);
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
