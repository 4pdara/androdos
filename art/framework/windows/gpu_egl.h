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
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>
#include "gpu_select.h"
#include "include/gpu/ganesh/gl/GrGLInterface.h"
namespace androdos_gpu {
// EGL_ANGLE_platform_angle (the platform; the attribute values are in
// gpu_select.h) and EGL_ANGLE_device_d3d (ANGLE's eglext_angle.h).
inline constexpr EGLint kPlatformAngle=static_cast<EGLint>(kAnglePlatform);
inline constexpr EGLint kDeviceExt=0x322C,kD3D11DeviceAngle=0x33A1;
// {54ec77fa-1377-44e6-8c32-88fd5f44c84c}
inline constexpr GUID kIidDxgiDevice={0x54ec77fa,0x1377,0x44e6,{0x8c,0x32,0x88,0xfd,0x5f,0x44,0xc8,0x4c}};
// EGL_KHR_debug (ANGLE reports every EGL error it raises, with its message).
inline constexpr EGLint kDebugMessageCritical=0x33B9,kDebugMessageError=0x33BA,kDebugMessageWarn=0x33BB,kDebugMessageInfo=0x33BC;
using DebugCallback=void (EGLAPIENTRY*)(EGLenum error,const char* command,EGLint type,void* thread_label,void* object_label,const char* message);
using DebugMessageControl=EGLint (EGLAPIENTRY*)(DebugCallback,const EGLAttrib*);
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
    DebugMessageControl debugMessageControl=nullptr;  // optional (EGL_KHR_debug)
};
template<typename T> inline bool load(HMODULE module,const char* name,T& slot){slot=reinterpret_cast<T>(GetProcAddress(module,name));return slot!=nullptr;}
// A6 shader time (art/framework/GPU-HOST.md "Shader cache"): the time each
// GL context spends compiling and linking shaders through ANGLE (the GLSL
// translation, ANGLE's HLSL compile and the driver's), and how many programs
// came from program binaries. Skia's GL interface and HWUI's
// eglGetProcAddress return these timed entry points for the five calls that
// compile, link, wait for a link or load a binary; each counts for the scope
// of the calling thread (HWUI's RenderThread, the presenter, the self-check).
enum ShaderScope : int {kScopeHwui=0,kScopePresenter=1,kScopeCheck=2,kScopeCount=3};
struct ShaderTimes {
    std::atomic<int64_t> compile_ns{0},link_ns{0},wait_ns{0},binary_ns{0};
    std::atomic<uint32_t> shaders{0},programs{0},binaries{0};
};
inline ShaderTimes& shader_times(int scope){static ShaderTimes times[kScopeCount];return times[scope>=0 && scope<kScopeCount?scope:0];}
inline thread_local int shader_scope=kScopeHwui;
inline int64_t steady_ns(){LARGE_INTEGER now{},frequency{};QueryPerformanceCounter(&now);QueryPerformanceFrequency(&frequency);
    return frequency.QuadPart>0?static_cast<int64_t>(static_cast<double>(now.QuadPart)*1e9/static_cast<double>(frequency.QuadPart)):0;}
namespace timed_gl {
using Compile=void (*)(unsigned);using Link=void (*)(unsigned);
using GetIv=void (*)(unsigned,unsigned,int*);using Binary=void (*)(unsigned,unsigned,const void*,int);
inline std::atomic<Compile> compile{nullptr};inline std::atomic<Link> link{nullptr};
inline std::atomic<GetIv> program_iv{nullptr},shader_iv{nullptr};inline std::atomic<Binary> binary{nullptr};
struct Span{std::atomic<int64_t>& total;int64_t from=steady_ns();~Span(){total.fetch_add(steady_ns()-from);}};
inline void compile_shader(unsigned shader){auto& t=shader_times(shader_scope);Span s{t.compile_ns};t.shaders.fetch_add(1);compile.load()(shader);}
inline void link_program(unsigned program){auto& t=shader_times(shader_scope);Span s{t.link_ns};t.programs.fetch_add(1);link.load()(program);}
inline void get_program_iv(unsigned program,unsigned name,int* value){Span s{shader_times(shader_scope).wait_ns};program_iv.load()(program,name,value);}
inline void get_shader_iv(unsigned shader,unsigned name,int* value){Span s{shader_times(shader_scope).wait_ns};shader_iv.load()(shader,name,value);}
inline void program_binary(unsigned program,unsigned format,const void* data,int length){
    auto& t=shader_times(shader_scope);Span s{t.binary_ns};t.binaries.fetch_add(1);binary.load()(program,format,data,length);}
// The timed entry point for `name`, or `real` itself.
template<typename F> inline F wrap(const char* name,F real) {
    if(!real || !name)return real;
    auto take=[&](auto& slot,auto timed){slot.store(reinterpret_cast<std::remove_reference_t<decltype(slot.load())>>(real));return reinterpret_cast<F>(timed);};
    if(!std::strcmp(name,"glCompileShader"))return take(compile,&compile_shader);
    if(!std::strcmp(name,"glLinkProgram"))return take(link,&link_program);
    if(!std::strcmp(name,"glGetProgramiv"))return take(program_iv,&get_program_iv);
    if(!std::strcmp(name,"glGetShaderiv"))return take(shader_iv,&get_shader_iv);
    if(!std::strcmp(name,"glProgramBinary") || !std::strcmp(name,"glProgramBinaryOES"))return take(binary,&program_binary);
    return real;
}
}
// HWUI's EGL (hwui_egl.cpp) reports its scope with the presenter's.
inline std::atomic<void (*)()> hwui_shader_report{nullptr};
// One line per scope (process end, GPU runs only).
inline void print_shader_times(const char* scope_name,int scope,int64_t display_ns) {
    auto& t=shader_times(scope);
    std::fprintf(stderr,"ANDRODOS_GPU_SHADERS=%s display_ms=%.1f programs=%u shaders=%u binaries=%u compile_ms=%.1f link_ms=%.1f wait_ms=%.1f binary_ms=%.1f\n",
        scope_name,display_ns/1e6,t.programs.load(),t.shaders.load(),t.binaries.load(),t.compile_ns.load()/1e6,t.link_ns.load()/1e6,t.wait_ns.load()/1e6,t.binary_ns.load()/1e6);
    std::fflush(stderr);
}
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
    if(auto proc=egl->getProcAddress(name))return timed_gl::wrap(name,reinterpret_cast<GrGLFuncPtr>(proc));
    return timed_gl::wrap(name,reinterpret_cast<GrGLFuncPtr>(GetProcAddress(egl->gles,name)));
}
// Loads ANGLE (only the staged copies and System32: D3D11, DXGI and the D3D
// compiler) and its entry points; false with a diagnostic line on failure.
// Every load failure names the module and the Windows error, as the
// AppContainer reports it.
inline bool load_egl(Egl& egl) {
    const auto egl_path=beside_this_module(L"libEGL.dll"),gles_path=beside_this_module(L"libGLESv2.dll");
    if(egl_path.empty() || gles_path.empty())return false;
    egl.gles=LoadLibraryExW(gles_path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!egl.gles){emit("ANDRODOS_GPU_LOAD_ERROR=libGLESv2 %lu",GetLastError());return false;}
    egl.egl=LoadLibraryExW(egl_path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!egl.egl){emit("ANDRODOS_GPU_LOAD_ERROR=libEGL %lu",GetLastError());return false;}
    // ANGLE's D3D11 backend compiles its shaders with the HLSL compiler of
    // System32, loaded on first use; a failure there would only show as a
    // failed draw, so it is loaded (and kept) here and its error reported.
    static std::atomic<bool> compiler_checked{false};
    if(!compiler_checked.exchange(true) && !LoadLibraryExW(L"d3dcompiler_47.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32))
        emit("ANDRODOS_GPU_LOAD_ERROR=d3dcompiler_47 %lu",GetLastError());
    if(!(load(egl.egl,"eglGetProcAddress",egl.getProcAddress) && load(egl.egl,"eglInitialize",egl.initialize) &&
         load(egl.egl,"eglTerminate",egl.terminate) && load(egl.egl,"eglQueryString",egl.queryString) &&
         load(egl.egl,"eglChooseConfig",egl.chooseConfig) && load(egl.egl,"eglCreatePbufferSurface",egl.createPbufferSurface) &&
         load(egl.egl,"eglCreateContext",egl.createContext) && load(egl.egl,"eglMakeCurrent",egl.makeCurrent) &&
         load(egl.egl,"eglDestroySurface",egl.destroySurface) && load(egl.egl,"eglDestroyContext",egl.destroyContext) &&
         load(egl.egl,"eglReleaseThread",egl.releaseThread) && load(egl.egl,"eglGetError",egl.getError) &&
         load(egl.egl,"eglCreateWindowSurface",egl.createWindowSurface) && load(egl.egl,"eglSwapBuffers",egl.swapBuffers) &&
         load(egl.egl,"eglQuerySurface",egl.querySurface) && load(egl.egl,"eglSwapInterval",egl.swapInterval))) {
        emit("ANDRODOS_GPU_LOAD_ERROR=egl-entry-points %lu",GetLastError());return false;
    }
    egl.getPlatformDisplay=reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(egl.getProcAddress("eglGetPlatformDisplayEXT"));
    egl.queryDisplayAttrib=reinterpret_cast<PFNEGLQUERYDISPLAYATTRIBEXTPROC>(egl.getProcAddress("eglQueryDisplayAttribEXT"));
    egl.queryDeviceAttrib=reinterpret_cast<PFNEGLQUERYDEVICEATTRIBEXTPROC>(egl.getProcAddress("eglQueryDeviceAttribEXT"));
    egl.debugMessageControl=reinterpret_cast<DebugMessageControl>(egl.getProcAddress("eglDebugMessageControlKHR"));
    return egl.getPlatformDisplay && egl.queryDisplayAttrib && egl.queryDeviceAttrib;
}
// The version resource of a loaded ANGLE module (FileVersion, as ANGLE's
// libEGL.rc/libGLESv2.rc write it), or "unknown". The module's path is only
// used to read it, never printed.
inline std::string module_version(HMODULE module) {
    if(!module)return "unknown";
    wchar_t path[32768]{};const DWORD length=GetModuleFileNameW(module,path,32768);
    HMODULE version=LoadLibraryExW(L"version.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!length || length>=32768 || !version)return "unknown";
    using Size=DWORD (WINAPI*)(LPCWSTR,LPDWORD);using Info=BOOL (WINAPI*)(LPCWSTR,DWORD,DWORD,LPVOID);using Query=BOOL (WINAPI*)(LPCVOID,LPCWSTR,LPVOID*,PUINT);
    auto size=reinterpret_cast<Size>(GetProcAddress(version,"GetFileVersionInfoSizeW"));
    auto info=reinterpret_cast<Info>(GetProcAddress(version,"GetFileVersionInfoW"));
    auto query=reinterpret_cast<Query>(GetProcAddress(version,"VerQueryValueW"));
    if(!size || !info || !query)return "unknown";
    DWORD ignored=0;const DWORD bytes=size(path,&ignored);if(!bytes || bytes>1024*1024)return "unknown";
    std::vector<unsigned char> data(bytes);if(!info(path,0,bytes,data.data()))return "unknown";
    VS_FIXEDFILEINFO* fixed=nullptr;UINT fixed_size=0;
    if(!query(data.data(),L"\\",reinterpret_cast<LPVOID*>(&fixed),&fixed_size) || !fixed || fixed_size<sizeof(VS_FIXEDFILEINFO))return "unknown";
    char text[64]{};std::snprintf(text,sizeof(text),"%lu.%lu.%lu.%lu",static_cast<unsigned long>(HIWORD(fixed->dwFileVersionMS)),static_cast<unsigned long>(LOWORD(fixed->dwFileVersionMS)),
        static_cast<unsigned long>(HIWORD(fixed->dwFileVersionLS)),static_cast<unsigned long>(LOWORD(fixed->dwFileVersionLS)));
    return text;
}
inline const char* text(const char* value){return value?value:"(null)";}
// Text from ANGLE in a diagnostic line: printable ASCII, no line breaks,
// bounded; anything that looks like a file path is dropped.
inline std::string printable(const char* value,size_t limit=240) {
    std::string out;if(!value)return out;
    for(const char* c=value;*c && out.size()<limit;++c)out+=(*c>=0x20 && *c<0x7f)?*c:' ';
    if(out.find(":\\")!=std::string::npos || out.find("\\\\")!=std::string::npos || out.find(":/")!=std::string::npos)return "(path removed)";
    return out;
}
// ANGLE's own messages for the EGL errors it raises (EGL_KHR_debug), while a
// display is being opened: ANDRODOS_GPU_ANGLE_DEBUG=type=... command=...
// error=0x... message=..., at most 32 per process.
inline void EGLAPIENTRY angle_debug_message(EGLenum error,const char* command,EGLint type,void*,void*,const char* message) {
    static std::atomic<int> count{0};
    if(count.fetch_add(1)>=32)return;
    const char* kind=type==kDebugMessageCritical?"critical":type==kDebugMessageError?"error":type==kDebugMessageWarn?"warn":type==kDebugMessageInfo?"info":"other";
    emit("ANDRODOS_GPU_ANGLE_DEBUG=type=%s command=%s error=0x%04x message=%s",kind,printable(command,64).c_str(),static_cast<unsigned>(error),printable(message).c_str());
}
inline void angle_debug(Egl& egl,bool on) {
    if(!egl.debugMessageControl)return;
    const EGLAttrib enabled[]={kDebugMessageCritical,EGL_TRUE,kDebugMessageError,EGL_TRUE,kDebugMessageWarn,EGL_TRUE,kDebugMessageInfo,EGL_FALSE,EGL_NONE};
    egl.debugMessageControl(on?angle_debug_message:nullptr,on?enabled:nullptr);
}
// What ANGLE reports about itself for a failed display: the versions of the
// staged libEGL/libGLESv2 and its client EGL_VERSION string (with EGL_NO_DISPLAY).
inline const std::string& angle_versions(Egl& egl) {
    static const std::string versions=[&]{
        std::string client=printable(egl.queryString(EGL_NO_DISPLAY,EGL_VERSION),96);
        for(auto& c:client)if(c==' ')c='_';
        std::string line="libEGL=";line+=module_version(egl.egl);line+=" libGLESv2=";line+=module_version(egl.gles);
        line+=" client=";line+=client.empty()?"unknown":client;
        return line;
    }();
    return versions;
}
// The D3D adapter behind a display (EGL_EXT_device_query, EGL_ANGLE_device_d3d).
inline bool adapter_desc(Egl& egl,EGLDisplay display,DXGI_ADAPTER_DESC& desc,unsigned& feature_level) {
    EGLAttrib device=0,d3d=0;bool found=false;
    if(egl.queryDisplayAttrib(display,kDeviceExt,&device) && device && egl.queryDeviceAttrib(reinterpret_cast<EGLDeviceEXT>(device),kD3D11DeviceAngle,&d3d) && d3d) {
        IDXGIDevice* dxgi=nullptr;IDXGIAdapter* adapter=nullptr;
        if(SUCCEEDED(reinterpret_cast<ID3D11Device*>(d3d)->QueryInterface(kIidDxgiDevice,reinterpret_cast<void**>(&dxgi))) && dxgi) {
            if(SUCCEEDED(dxgi->GetAdapter(&adapter)) && adapter && SUCCEEDED(adapter->GetDesc(&desc))) {
                feature_level=static_cast<unsigned>(reinterpret_cast<ID3D11Device*>(d3d)->GetFeatureLevel());found=true;
            }
            if(adapter)adapter->Release();
            dxgi->Release();
        }
    }
    return found;
}
inline std::string adapter_of(Egl& egl,EGLDisplay display) {
    DXGI_ADAPTER_DESC desc{};unsigned level=0;
    if(!adapter_desc(egl,display,desc,level))return {};
    char name[256]{};WideCharToMultiByte(CP_UTF8,0,desc.Description,-1,name,sizeof(name)-1,nullptr,nullptr);
    char line[384]{};std::snprintf(line,sizeof(line),"%s|vendor=0x%04x|device=0x%04x|feature_level=0x%x",name,desc.VendorId,desc.DeviceId,level);
    return line;
}
// The display request that opened (open_display).
struct DisplayAttempt {const char* name="none";bool warp=false,luid=false;};
// The display for a choice (gpu_select.h): WARP; the hardware adapter by its
// LUID, then (if that request fails, and not for a test candidate) ANGLE's
// default hardware adapter without a LUID; or for ANDRODOS_GPU=1 the default
// hardware adapter and WARP if it fails. Returns the initialized display and
// which request opened it. Each failed request is reported on one line:
//   ANDRODOS_GPU_DISPLAY_ERROR=step=getPlatformDisplay|initialize attempt=...
//     egl_error=0x... attributes=[NAME=VALUE,...] luid=HIGH:LOW
//     libEGL=... libGLESv2=... client=...
// with ANGLE's own messages (ANDRODOS_GPU_ANGLE_DEBUG) before it.
// debug: ANGLE's EGL_KHR_debug messages while the display opens. Only the
// self-check asks for them: it runs when the resource module registers,
// before HWUI's RenderThread or the presenter exist, and ANGLE's debug
// callback is process-wide (it would run on whichever thread raised an EGL
// error). The presenter opens its display without it.
inline EGLDisplay open_display(Egl& egl,const Choice& choice,bool& warp,DisplayAttempt* used=nullptr,bool debug=false) {
    std::vector<DisplayAttempt> attempts;
    if(choice.device==Device::Warp)attempts.push_back({"warp",true,false});
    else if(choice.device==Device::DefaultAdapter){attempts.push_back({"default-hardware",false,false});attempts.push_back({"warp",true,false});}
    else if(choice.device==Device::Hardware) {
        if(choice.has_luid)attempts.push_back({"luid",false,true});
        if(!choice.has_luid || !choice.test_candidate)attempts.push_back({"default-hardware",false,false});
    }
    if(debug)angle_debug(egl,true);
    EGLDisplay display=EGL_NO_DISPLAY;
    for(const auto& attempt:attempts) {
        std::vector<intptr_t> list;
        if(attempt.warp){Choice software;software.device=Device::Warp;platform_attributes(software,true,list);}
        else if(attempt.luid)platform_attributes(choice,false,list);
        else default_hardware_attributes(list);
        std::vector<EGLint> attributes;for(const auto value:list)attributes.push_back(static_cast<EGLint>(value));
        attributes.push_back(EGL_NONE);
        const char* step="getPlatformDisplay";EGLint major=0,minor=0;
        display=egl.getPlatformDisplay(kPlatformAngle,EGL_DEFAULT_DISPLAY,attributes.data());
        if(display!=EGL_NO_DISPLAY){step="initialize";if(!egl.initialize(display,&major,&minor))display=EGL_NO_DISPLAY;}
        if(display!=EGL_NO_DISPLAY){warp=attempt.warp;if(used)*used=attempt;break;}
        const EGLint error=egl.getError();
        emit("ANDRODOS_GPU_DISPLAY_ERROR=step=%s attempt=%s egl_error=0x%04x attributes=[%s] luid=%s %s",step,attempt.name,static_cast<unsigned>(error),
            attribute_names(list).c_str(),choice.has_luid && attempt.luid?luid_text(choice.luid).c_str():"none",angle_versions(egl).c_str());
    }
    if(debug)angle_debug(egl,false);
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
}
