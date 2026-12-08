// SPDX-License-Identifier: Apache-2.0
// A5 (art/framework/GPU-HOST.md): ANGLE's EGL loaded from the copies staged
// beside the resource provider, and an EGL display on its Direct3D 11 backend.
// Shared by the GPU check and the window presenter; no global state.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <string>
#include <vector>
#include "gpu_select.h"
#include "include/gpu/ganesh/gl/GrGLInterface.h"
namespace androdos_gpu {
// EGL_ANGLE_platform_angle(_d3d) and EGL_ANGLE_device_d3d (ANGLE's eglext_angle.h).
inline constexpr EGLint kPlatformAngle=0x3202,kPlatformAngleType=0x3203,kPlatformAngleTypeD3D11=0x3208,
    kPlatformAngleDeviceType=0x3209,kPlatformAngleDeviceTypeHardware=0x322A,kPlatformAngleDeviceTypeWarp=0x320B;
inline constexpr EGLint kDeviceExt=0x322C,kD3D11DeviceAngle=0x33A1;
// {54ec77fa-1377-44e6-8c32-88fd5f44c84c}
inline constexpr GUID kIidDxgiDevice={0x54ec77fa,0x1377,0x44e6,{0x8c,0x32,0x88,0xfd,0x5f,0x44,0xc8,0x4c}};
struct Egl {
    HMODULE egl=nullptr,gles=nullptr;
    decltype(&eglCreateWindowSurface) createWindowSurface=nullptr;
    decltype(&eglSwapBuffers) swapBuffers=nullptr;
    decltype(&eglQuerySurface) querySurface=nullptr;
    decltype(&eglSwapInterval) swapInterval=nullptr;
    decltype(&eglGetProcAddress) getProcAddress=nullptr;
    decltype(&eglInitialize) initialize=nullptr;
    decltype(&eglTerminate) terminate=nullptr;
    decltype(&eglQueryString) queryString=nullptr;
    decltype(&eglChooseConfig) chooseConfig=nullptr;
    decltype(&eglCreatePbufferSurface) createPbufferSurface=nullptr;
    decltype(&eglCreateContext) createContext=nullptr;
    decltype(&eglMakeCurrent) makeCurrent=nullptr;
    decltype(&eglDestroySurface) destroySurface=nullptr;
    decltype(&eglDestroyContext) destroyContext=nullptr;
    decltype(&eglReleaseThread) releaseThread=nullptr;
    decltype(&eglGetError) getError=nullptr;
    PFNEGLGETPLATFORMDISPLAYEXTPROC getPlatformDisplay=nullptr;
    PFNEGLQUERYDISPLAYATTRIBEXTPROC queryDisplayAttrib=nullptr;
    PFNEGLQUERYDEVICEATTRIBEXTPROC queryDeviceAttrib=nullptr;
};
template<typename T> inline bool load(HMODULE module,const char* name,T& slot){slot=reinterpret_cast<T>(GetProcAddress(module,name));return slot!=nullptr;}
inline std::wstring beside_this_module(const wchar_t* name) {
    HMODULE self=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&beside_this_module),&self))return {};
    wchar_t path[32768]{};const DWORD length=GetModuleFileNameW(self,path,32768);
    if(!length || length>=32768)return {};
    std::wstring directory(path,length);directory.resize(directory.find_last_of(L'\\')+1);
    return directory+name;
}
inline GrGLFuncPtr gl_proc(void* context,const char name[]) {
    auto* egl=static_cast<Egl*>(context);
    if(auto proc=egl->getProcAddress(name))return reinterpret_cast<GrGLFuncPtr>(proc);
    return reinterpret_cast<GrGLFuncPtr>(GetProcAddress(egl->gles,name));
}
// Loads ANGLE (only the staged copies and System32: D3D11, DXGI and the D3D
// compiler) and its entry points; false with a diagnostic line on failure.
inline bool load_egl(Egl& egl) {
    const auto egl_path=beside_this_module(L"libEGL.dll"),gles_path=beside_this_module(L"libGLESv2.dll");
    if(egl_path.empty() || gles_path.empty())return false;
    egl.gles=LoadLibraryExW(gles_path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!egl.gles){std::fprintf(stderr,"ANDRODOS_GPU_LOAD_ERROR=libGLESv2 %lu\n",GetLastError());return false;}
    egl.egl=LoadLibraryExW(egl_path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!egl.egl){std::fprintf(stderr,"ANDRODOS_GPU_LOAD_ERROR=libEGL %lu\n",GetLastError());return false;}
    if(!(load(egl.egl,"eglGetProcAddress",egl.getProcAddress) && load(egl.egl,"eglInitialize",egl.initialize) &&
         load(egl.egl,"eglTerminate",egl.terminate) && load(egl.egl,"eglQueryString",egl.queryString) &&
         load(egl.egl,"eglChooseConfig",egl.chooseConfig) && load(egl.egl,"eglCreatePbufferSurface",egl.createPbufferSurface) &&
         load(egl.egl,"eglCreateContext",egl.createContext) && load(egl.egl,"eglMakeCurrent",egl.makeCurrent) &&
         load(egl.egl,"eglDestroySurface",egl.destroySurface) && load(egl.egl,"eglDestroyContext",egl.destroyContext) &&
         load(egl.egl,"eglReleaseThread",egl.releaseThread) && load(egl.egl,"eglGetError",egl.getError) &&
         load(egl.egl,"eglCreateWindowSurface",egl.createWindowSurface) && load(egl.egl,"eglSwapBuffers",egl.swapBuffers) &&
         load(egl.egl,"eglQuerySurface",egl.querySurface) && load(egl.egl,"eglSwapInterval",egl.swapInterval)))return false;
    egl.getPlatformDisplay=reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(egl.getProcAddress("eglGetPlatformDisplayEXT"));
    egl.queryDisplayAttrib=reinterpret_cast<PFNEGLQUERYDISPLAYATTRIBEXTPROC>(egl.getProcAddress("eglQueryDisplayAttribEXT"));
    egl.queryDeviceAttrib=reinterpret_cast<PFNEGLQUERYDEVICEATTRIBEXTPROC>(egl.getProcAddress("eglQueryDeviceAttribEXT"));
    return egl.getPlatformDisplay && egl.queryDisplayAttrib && egl.queryDeviceAttrib;
}
// The display for a choice (gpu_select.h): WARP, the hardware adapter by its
// LUID, or for ANDRODOS_GPU=1 the default hardware adapter and WARP if it
// fails. Returns the initialized display; warp tells which one.
inline EGLDisplay open_display(Egl& egl,const Choice& choice,bool& warp) {
    EGLDisplay display=EGL_NO_DISPLAY;EGLint major=0,minor=0;warp=choice.device==Device::Warp;
    for(int attempt=0;attempt<2 && display==EGL_NO_DISPLAY;++attempt) {
        std::vector<intptr_t> list;platform_attributes(choice,warp,list);
        std::vector<EGLint> attributes;for(const auto value:list)attributes.push_back(static_cast<EGLint>(value));
        attributes.push_back(EGL_NONE);
        display=egl.getPlatformDisplay(kPlatformAngle,EGL_DEFAULT_DISPLAY,attributes.data());
        if(display!=EGL_NO_DISPLAY && !egl.initialize(display,&major,&minor)) {
            std::fprintf(stderr,"ANDRODOS_GPU_INITIALIZE_ERROR=%s 0x%x\n",warp?"warp":"hardware",egl.getError());
            display=EGL_NO_DISPLAY;
        }
        if(display==EGL_NO_DISPLAY){if(warp || choice.device!=Device::DefaultAdapter)break;warp=true;}
    }
    return display;
}
// EGL_EXT_create_context_robustness: contexts that report a reset (device
// removed, driver reset, or GL_CHROMIUM_lose_context in the tests) through
// glGetGraphicsResetStatusEXT instead of only dropping their work.
inline constexpr EGLint kResetNotificationStrategy=0x3138,kLoseContextOnReset=0x31BF;
inline bool has_extension(const char* list,const char* name) {
    if(!list)return false;const std::string padded=std::string(" ")+list+" ";
    return padded.find(std::string(" ")+name+" ")!=std::string::npos;
}
// What reports a lost device for the current context of the display, or
// null: the GL reset status (robust contexts), or Direct3D's removed-device
// reason for the display's device.
inline const char* loss_signal(Egl& egl,EGLDisplay display) {
    using ResetStatus=unsigned (*)();
    static const auto status=reinterpret_cast<ResetStatus>(egl.getProcAddress("glGetGraphicsResetStatusEXT"));
    if(status && status()!=0)return "reset-status";
    EGLAttrib device=0,d3d=0;
    if(display!=EGL_NO_DISPLAY && egl.queryDisplayAttrib(display,kDeviceExt,&device) && device &&
       egl.queryDeviceAttrib(reinterpret_cast<EGLDeviceEXT>(device),kD3D11DeviceAngle,&d3d) && d3d &&
       reinterpret_cast<ID3D11Device*>(d3d)->GetDeviceRemovedReason()!=S_OK)return "device-removed";
    return nullptr;
}
// Test only (ANDRODOS_GPU_TEST=device-lost): the current context becomes lost
// as a GPU reset makes it lost (ANGLE's GL_CHROMIUM_lose_context).
inline bool lose_current_context(Egl& egl) {
    using LoseContext=void (*)(unsigned,unsigned);
    static const auto lose=reinterpret_cast<LoseContext>(egl.getProcAddress("glLoseContextCHROMIUM"));
    if(!lose)return false;
    lose(0x8253 /*GL_GUILTY_CONTEXT_RESET*/,0x8254 /*GL_INNOCENT_CONTEXT_RESET*/);return true;
}
// The D3D adapter behind the display (EGL_EXT_device_query, EGL_ANGLE_device_d3d).
inline std::string adapter_of(Egl& egl,EGLDisplay display) {
    EGLAttrib device=0,d3d=0;std::string result;
    if(egl.queryDisplayAttrib(display,kDeviceExt,&device) && device && egl.queryDeviceAttrib(reinterpret_cast<EGLDeviceEXT>(device),kD3D11DeviceAngle,&d3d) && d3d) {
        IDXGIDevice* dxgi=nullptr;IDXGIAdapter* adapter=nullptr;DXGI_ADAPTER_DESC desc{};
        if(SUCCEEDED(reinterpret_cast<ID3D11Device*>(d3d)->QueryInterface(kIidDxgiDevice,reinterpret_cast<void**>(&dxgi))) && dxgi) {
            if(SUCCEEDED(dxgi->GetAdapter(&adapter)) && adapter && SUCCEEDED(adapter->GetDesc(&desc))) {
                char name[256]{};WideCharToMultiByte(CP_UTF8,0,desc.Description,-1,name,sizeof(name)-1,nullptr,nullptr);
                char line[384]{};std::snprintf(line,sizeof(line),"%s|vendor=0x%04x|device=0x%04x|feature_level=0x%x",name,desc.VendorId,desc.DeviceId,
                    static_cast<unsigned>(reinterpret_cast<ID3D11Device*>(d3d)->GetFeatureLevel()));
                result=line;
            }
            if(adapter)adapter->Release();
            dxgi->Release();
        }
    }
    return result;
}
inline const char* text(const char* value){return value?value:"(null)";}
}
