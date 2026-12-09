// SPDX-License-Identifier: Apache-2.0
// gpu-diagnose (art/framework/GPU-HOST.md "Owner diagnosis"): what this PC's
// GPU path sees, as one short JSON object with no user name, computer name or
// path. The same probe runs in the engine's own process (outside) and in a
// disposable AppContainer (inside, sandbox.cpp), which is where an app's GPU
// selection and ANGLE run:
//   adapters      every DXGI adapter (name, PCI vendor/device, software or
//                 remote, LUID) and Direct3D 11 device creation on it
//                 (HRESULT and feature level);
//   d3dcompiler   whether System32's HLSL compiler loads (ANGLE's D3D11
//                 backend compiles its shaders with it);
//   angle         the staged libEGL/libGLESv2: load result, file versions,
//                 client EGL_VERSION and the client extensions the GPU path
//                 needs;
//   attempts      each display request the GPU path makes, with the same
//                 attributes (gpu_select.h): the chosen hardware adapter by
//                 LUID, ANGLE's default hardware adapter, WARP. For each:
//                 eglGetPlatformDisplayEXT and eglInitialize with eglGetError,
//                 the adapter ANGLE opened, an ES 3 context made current, and
//                 ANGLE's own messages (EGL_KHR_debug).
// Nothing here draws or selects a renderer.
#include "sandbox.hpp"
#include <d3d11.h>
#include <dxgi.h>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace androdos {
namespace {
// EGL 1.5 and the ANGLE extensions, as ANGLE's headers define them.
using EGLint = int32_t;
using EGLenum = unsigned int;
using EGLBoolean = unsigned int;
using EGLAttrib = intptr_t;
using EGLDisplay = void*;
using EGLConfig = void*;
using EGLSurface = void*;
using EGLContext = void*;
constexpr EGLint kNone = 0x3038, kVendor = 0x3053, kVersion = 0x3054, kExtensions = 0x3055;
constexpr EGLint kRedSize = 0x3024, kGreenSize = 0x3023, kBlueSize = 0x3022, kAlphaSize = 0x3021, kSurfaceType = 0x3033,
    kPbufferBit = 0x0001, kRenderableType = 0x3040, kOpenGlEs3Bit = 0x0040, kWidth = 0x3057, kHeight = 0x3056, kContextClientVersion = 0x3098;
constexpr EGLint kPlatformAngle = 0x3202, kPlatformAngleType = 0x3203, kPlatformAngleTypeD3D11 = 0x3208, kDeviceType = 0x3209,
    kDeviceTypeHardware = 0x320A, kDeviceTypeWarp = 0x320B, kLuidHigh = 0x34A0, kLuidLow = 0x34A1;
constexpr EGLint kDeviceExt = 0x322C, kD3D11DeviceAngle = 0x33A1;
constexpr EGLint kDebugCritical = 0x33B9, kDebugError = 0x33BA, kDebugWarn = 0x33BB, kDebugInfo = 0x33BC;
using DebugCallback = void (WINAPI*)(EGLenum, const char*, EGLint, void*, void*, const char*);
struct Egl {
    HMODULE egl = nullptr, gles = nullptr;
    void* (WINAPI* getProcAddress)(const char*) = nullptr;
    EGLDisplay (WINAPI* getPlatformDisplay)(EGLenum, void*, const EGLint*) = nullptr;
    EGLBoolean (WINAPI* initialize)(EGLDisplay, EGLint*, EGLint*) = nullptr;
    EGLBoolean (WINAPI* terminate)(EGLDisplay) = nullptr;
    EGLint (WINAPI* getError)() = nullptr;
    const char* (WINAPI* queryString)(EGLDisplay, EGLint) = nullptr;
    EGLBoolean (WINAPI* queryDisplayAttrib)(EGLDisplay, EGLint, EGLAttrib*) = nullptr;
    EGLBoolean (WINAPI* queryDeviceAttrib)(void*, EGLint, EGLAttrib*) = nullptr;
    EGLint (WINAPI* debugMessageControl)(DebugCallback, const EGLAttrib*) = nullptr;
    EGLBoolean (WINAPI* chooseConfig)(EGLDisplay, const EGLint*, EGLConfig*, EGLint, EGLint*) = nullptr;
    EGLSurface (WINAPI* createPbufferSurface)(EGLDisplay, EGLConfig, const EGLint*) = nullptr;
    EGLContext (WINAPI* createContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint*) = nullptr;
    EGLBoolean (WINAPI* makeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext) = nullptr;
    EGLBoolean (WINAPI* destroySurface)(EGLDisplay, EGLSurface) = nullptr;
    EGLBoolean (WINAPI* destroyContext)(EGLDisplay, EGLContext) = nullptr;
    EGLBoolean (WINAPI* releaseThread)() = nullptr;
};
template <typename T> bool resolve(HMODULE module, const char* name, T& slot) {
    slot = reinterpret_cast<T>(GetProcAddress(module, name));
    return slot != nullptr;
}
// A JSON string of printable ASCII (other characters as \u escapes).
std::string quoted(const std::wstring& text) {
    std::string out = "\"";
    for (const wchar_t c : text) {
        if (c == L'"' || c == L'\\') { out += '\\'; out += static_cast<char>(c); }
        else if (c >= 0x20 && c < 0x7f) out += static_cast<char>(c);
        else { char escape[8]{}; std::snprintf(escape, sizeof(escape), "\\u%04x", static_cast<unsigned>(c)); out += escape; }
    }
    return out + "\"";
}
std::string quoted(const char* text) {
    std::wstring wide;
    if (text) for (const char* c = text; *c && wide.size() < 400; ++c) wide += static_cast<wchar_t>(static_cast<unsigned char>(*c));
    return quoted(wide);
}
// Text from ANGLE: anything that looks like a file path is dropped.
std::string safe(const char* text) {
    const std::string value = text ? text : "";
    if (value.find(":\\") != std::string::npos || value.find(":/") != std::string::npos || value.find("\\\\") != std::string::npos) return "\"(path removed)\"";
    return quoted(value.c_str());
}
std::string hex(uint64_t value, int digits = 8) {
    char text[32]{}; std::snprintf(text, sizeof(text), "\"0x%0*llx\"", digits, static_cast<unsigned long long>(value));
    return text;
}
std::string luid(const LUID& value) {
    char text[40]{};
    std::snprintf(text, sizeof(text), "\"0x%08lx:0x%08lx\"", static_cast<unsigned long>(value.HighPart), static_cast<unsigned long>(value.LowPart));
    return text;
}
std::string version_of(HMODULE module) {
    std::wstring path(32768, L'\0');
    const DWORD length = module ? GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size())) : 0;
    HMODULE version = LoadLibraryExW(L"version.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!length || length >= path.size() || !version) return "\"unknown\"";
    path.resize(length);
    using Size = DWORD (WINAPI*)(LPCWSTR, LPDWORD); using Info = BOOL (WINAPI*)(LPCWSTR, DWORD, DWORD, LPVOID);
    using Query = BOOL (WINAPI*)(LPCVOID, LPCWSTR, LPVOID*, PUINT);
    Size size = nullptr; Info info = nullptr; Query query = nullptr;
    if (!resolve(version, "GetFileVersionInfoSizeW", size) || !resolve(version, "GetFileVersionInfoW", info) || !resolve(version, "VerQueryValueW", query))
        return "\"unknown\"";
    DWORD ignored = 0; const DWORD bytes = size(path.c_str(), &ignored);
    if (!bytes || bytes > 1024 * 1024) return "\"unknown\"";
    std::vector<unsigned char> data(bytes);
    VS_FIXEDFILEINFO* fixed = nullptr; UINT fixed_size = 0;
    if (!info(path.c_str(), 0, bytes, data.data()) || !query(data.data(), L"\\", reinterpret_cast<LPVOID*>(&fixed), &fixed_size) ||
        !fixed || fixed_size < sizeof(VS_FIXEDFILEINFO)) return "\"unknown\"";
    char text[64]{};
    std::snprintf(text, sizeof(text), "\"%u.%u.%u.%u\"", static_cast<unsigned>(HIWORD(fixed->dwFileVersionMS)), static_cast<unsigned>(LOWORD(fixed->dwFileVersionMS)),
        static_cast<unsigned>(HIWORD(fixed->dwFileVersionLS)), static_cast<unsigned>(LOWORD(fixed->dwFileVersionLS)));
    return text;
}
// ANGLE's messages for the current attempt (EGL_KHR_debug).
std::vector<std::string>* debug_messages = nullptr;
void WINAPI collect_debug(EGLenum error, const char* command, EGLint type, void*, void*, const char* message) {
    if (!debug_messages || debug_messages->size() >= 8) return;
    const char* kind = type == kDebugCritical ? "critical" : type == kDebugError ? "error" : type == kDebugWarn ? "warn" : type == kDebugInfo ? "info" : "other";
    debug_messages->push_back(std::string("{\"type\":\"") + kind + "\",\"command\":" + safe(command) + ",\"error\":" + hex(error, 4) +
        ",\"message\":" + safe(message) + "}");
}
struct Adapter { DXGI_ADAPTER_DESC1 desc{}; HRESULT d3d11 = S_OK; D3D_FEATURE_LEVEL level{}; };
std::vector<Adapter> adapters(std::string& error) {
    std::vector<Adapter> found;
    HMODULE dxgi = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE d3d11 = LoadLibraryExW(L"d3d11.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dxgi || !d3d11) { error = "load-" + std::string(!dxgi ? "dxgi" : "d3d11") + "-" + std::to_string(GetLastError()); return found; }
    using CreateFactory = HRESULT (WINAPI*)(REFIID, void**);
    CreateFactory create_factory = nullptr; PFN_D3D11_CREATE_DEVICE create_device = nullptr;
    if (!resolve(dxgi, "CreateDXGIFactory1", create_factory) || !resolve(d3d11, "D3D11CreateDevice", create_device)) { error = "entry-points"; return found; }
    IDXGIFactory1* factory = nullptr;
    const HRESULT created = create_factory(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory));
    if (FAILED(created) || !factory) { error = "factory-" + std::to_string(static_cast<unsigned long>(created)); return found; }
    for (UINT index = 0; index < 16; ++index) {
        IDXGIAdapter1* adapter = nullptr;
        if (factory->EnumAdapters1(index, &adapter) != S_OK || !adapter) break;
        Adapter row;
        if (SUCCEEDED(adapter->GetDesc1(&row.desc))) {
            const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
            ID3D11Device* device = nullptr;
            row.d3d11 = create_device(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels, 4, D3D11_SDK_VERSION, &device, &row.level, nullptr);
            if (row.d3d11 == E_INVALIDARG) row.d3d11 = create_device(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels + 1, 3, D3D11_SDK_VERSION, &device, &row.level, nullptr);
            if (device) device->Release();
            found.push_back(row);
        }
        adapter->Release();
    }
    factory->Release();
    return found;
}
bool load_angle(Egl& egl, const std::wstring& directory, std::string& error) {
    egl.gles = LoadLibraryExW((directory + L"\\libGLESv2.dll").c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!egl.gles) { error = "libGLESv2-" + std::to_string(GetLastError()); return false; }
    egl.egl = LoadLibraryExW((directory + L"\\libEGL.dll").c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!egl.egl) { error = "libEGL-" + std::to_string(GetLastError()); return false; }
    if (!(resolve(egl.egl, "eglGetProcAddress", egl.getProcAddress) && resolve(egl.egl, "eglInitialize", egl.initialize) &&
          resolve(egl.egl, "eglTerminate", egl.terminate) && resolve(egl.egl, "eglGetError", egl.getError) &&
          resolve(egl.egl, "eglQueryString", egl.queryString) && resolve(egl.egl, "eglChooseConfig", egl.chooseConfig) &&
          resolve(egl.egl, "eglCreatePbufferSurface", egl.createPbufferSurface) && resolve(egl.egl, "eglCreateContext", egl.createContext) &&
          resolve(egl.egl, "eglMakeCurrent", egl.makeCurrent) && resolve(egl.egl, "eglDestroySurface", egl.destroySurface) &&
          resolve(egl.egl, "eglDestroyContext", egl.destroyContext) && resolve(egl.egl, "eglReleaseThread", egl.releaseThread))) {
        error = "entry-points"; return false;
    }
    egl.getPlatformDisplay = reinterpret_cast<decltype(egl.getPlatformDisplay)>(egl.getProcAddress("eglGetPlatformDisplayEXT"));
    egl.queryDisplayAttrib = reinterpret_cast<decltype(egl.queryDisplayAttrib)>(egl.getProcAddress("eglQueryDisplayAttribEXT"));
    egl.queryDeviceAttrib = reinterpret_cast<decltype(egl.queryDeviceAttrib)>(egl.getProcAddress("eglQueryDeviceAttribEXT"));
    egl.debugMessageControl = reinterpret_cast<decltype(egl.debugMessageControl)>(egl.getProcAddress("eglDebugMessageControlKHR"));
    if (!egl.getPlatformDisplay || !egl.queryDisplayAttrib || !egl.queryDeviceAttrib) { error = "platform-entry-points"; return false; }
    return true;
}
bool has(const char* list, const char* name) {
    if (!list) return false;
    const std::string padded = std::string(" ") + list + " ";
    return padded.find(std::string(" ") + name + " ") != std::string::npos;
}
// One display request with the GPU path's attributes, as JSON.
std::string attempt(Egl& egl, const char* name, const std::vector<EGLint>& request, const LUID* requested) {
    std::vector<std::string> messages; debug_messages = &messages;
    const EGLAttrib debug_on[] = {kDebugCritical, 1, kDebugError, 1, kDebugWarn, 1, kDebugInfo, 0, kNone};
    if (egl.debugMessageControl) egl.debugMessageControl(collect_debug, debug_on);
    std::string out = std::string("{\"attempt\":\"") + name + "\"";
    if (requested) out += ",\"luid\":" + luid(*requested);
    std::string result = "ok";
    EGLDisplay display = egl.getPlatformDisplay(static_cast<EGLenum>(kPlatformAngle), nullptr, request.data());
    if (!display) { result = "getPlatformDisplay-failed"; out += ",\"get_platform_display_error\":" + hex(static_cast<uint32_t>(egl.getError()), 4); }
    EGLint major = 0, minor = 0;
    if (display && !egl.initialize(display, &major, &minor)) {
        result = "initialize-failed"; out += ",\"initialize_error\":" + hex(static_cast<uint32_t>(egl.getError()), 4); display = nullptr;
    }
    if (display) {
        out += ",\"egl_vendor\":" + safe(egl.queryString(display, kVendor)) + ",\"egl_version\":" + safe(egl.queryString(display, kVersion));
        EGLAttrib device = 0, d3d = 0;
        if (egl.queryDisplayAttrib(display, kDeviceExt, &device) && device && egl.queryDeviceAttrib(reinterpret_cast<void*>(device), kD3D11DeviceAngle, &d3d) && d3d) {
            auto* d3d_device = reinterpret_cast<ID3D11Device*>(d3d);
            IDXGIDevice* dxgi = nullptr; IDXGIAdapter* adapter = nullptr; DXGI_ADAPTER_DESC desc{};
            if (SUCCEEDED(d3d_device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi))) && dxgi &&
                SUCCEEDED(dxgi->GetAdapter(&adapter)) && adapter && SUCCEEDED(adapter->GetDesc(&desc))) {
                out += ",\"adapter\":" + quoted(desc.Description) + ",\"vendor\":" + hex(desc.VendorId, 4) + ",\"device\":" + hex(desc.DeviceId, 4) +
                    ",\"adapter_luid\":" + luid(desc.AdapterLuid) + ",\"feature_level\":" + hex(static_cast<uint32_t>(d3d_device->GetFeatureLevel()), 4);
                if (requested) out += std::string(",\"luid_match\":") +
                    (desc.AdapterLuid.HighPart == requested->HighPart && desc.AdapterLuid.LowPart == requested->LowPart ? "true" : "false");
            }
            if (adapter) adapter->Release();
            if (dxgi) dxgi->Release();
        }
        // An OpenGL ES 3 context on a pbuffer, made current (what the
        // self-check does before drawing).
        const EGLint config_attributes[] = {kRedSize, 8, kGreenSize, 8, kBlueSize, 8, kAlphaSize, 8, kSurfaceType, kPbufferBit,
            kRenderableType, kOpenGlEs3Bit, kNone};
        EGLConfig config = nullptr; EGLint configs = 0; EGLSurface surface = nullptr; EGLContext context = nullptr;
        const EGLint surface_attributes[] = {kWidth, 16, kHeight, 16, kNone};
        const EGLint context_attributes[] = {kContextClientVersion, 3, kNone};
        const char* context_result = "ok";
        if (!egl.chooseConfig(display, config_attributes, &config, 1, &configs) || configs != 1) context_result = "no-config";
        if (configs == 1) surface = egl.createPbufferSurface(display, config, surface_attributes);
        if (configs == 1 && !surface) context_result = "pbuffer-failed";
        if (surface) context = egl.createContext(display, config, nullptr, context_attributes);
        if (surface && !context) context_result = "context-failed";
        if (context && !egl.makeCurrent(display, surface, surface, context)) context_result = "make-current-failed";
        out += std::string(",\"context\":\"") + context_result + "\"";
        if (std::string(context_result) != "ok") out += ",\"context_error\":" + hex(static_cast<uint32_t>(egl.getError()), 4);
        egl.makeCurrent(display, nullptr, nullptr, nullptr);
        if (context) egl.destroyContext(display, context);
        if (surface) egl.destroySurface(display, surface);
        egl.terminate(display); egl.releaseThread();
    }
    if (egl.debugMessageControl) egl.debugMessageControl(nullptr, nullptr);
    debug_messages = nullptr;
    out += ",\"result\":\"" + result + "\",\"angle_debug\":[";
    for (size_t i = 0; i < messages.size(); ++i) out += (i ? "," : "") + messages[i];
    return out + "]}";
}
}

std::string gpu_diagnose_probe(const std::wstring& angle_directory) {
    std::string out = "{\"appcontainer\":" + std::string(process_sid(GetCurrentProcess()).empty() ? "false" : "true");
    std::string error;
    const auto found = adapters(error);
    out += ",\"adapters\":[";
    const Adapter* chosen = nullptr; const Adapter* basic_render = nullptr;
    for (size_t i = 0; i < found.size(); ++i) {
        const auto& a = found[i];
        const bool software = (a.desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0, remote = (a.desc.Flags & DXGI_ADAPTER_FLAG_REMOTE) != 0;
        if (!chosen && !software && !remote && a.desc.VendorId != 0x1414 && SUCCEEDED(a.d3d11) && a.level >= D3D_FEATURE_LEVEL_11_0) chosen = &a;
        if (!basic_render && a.desc.VendorId == 0x1414 && a.desc.DeviceId == 0x008c) basic_render = &a;
        out += std::string(i ? "," : "") + "{\"name\":" + quoted(a.desc.Description) + ",\"vendor\":" + hex(a.desc.VendorId, 4) +
            ",\"device\":" + hex(a.desc.DeviceId, 4) + ",\"software\":" + (software ? "true" : "false") + ",\"remote\":" + (remote ? "true" : "false") +
            ",\"luid\":" + luid(a.desc.AdapterLuid) + ",\"d3d11_hresult\":" + hex(static_cast<uint32_t>(a.d3d11)) +
            ",\"d3d11_feature_level\":" + (SUCCEEDED(a.d3d11) ? hex(static_cast<uint32_t>(a.level), 4) : std::string("null")) + "}";
    }
    out += "]";
    if (!error.empty()) out += ",\"adapters_error\":\"" + error + "\"";
    const HMODULE compiler = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    out += ",\"d3dcompiler_47\":" + (compiler ? std::string("\"ok\"") : "\"error-" + std::to_string(GetLastError()) + "\"");
    Egl egl;
    if (!load_angle(egl, angle_directory, error)) return out + ",\"angle\":{\"load\":\"" + error + "\"},\"attempts\":[]}";
    const char* client = egl.queryString(nullptr, kExtensions);
    out += ",\"angle\":{\"load\":\"ok\",\"libEGL\":" + version_of(egl.egl) + ",\"libGLESv2\":" + version_of(egl.gles) +
        ",\"client_version\":" + safe(egl.queryString(nullptr, kVersion)) +
        ",\"platform_angle\":" + (has(client, "EGL_ANGLE_platform_angle") ? "true" : "false") +
        ",\"platform_angle_d3d\":" + (has(client, "EGL_ANGLE_platform_angle_d3d") ? "true" : "false") +
        ",\"platform_angle_d3d_luid\":" + (has(client, "EGL_ANGLE_platform_angle_d3d_luid") ? "true" : "false") +
        ",\"khr_debug\":" + (has(client, "EGL_KHR_debug") ? "true" : "false") + "}";
    out += ",\"attempts\":[";
    // The hardware adapter automatic selection would choose, by LUID (or, on
    // a PC without one, the Basic Render Driver's LUID: the same request).
    const Adapter* by_luid = chosen ? chosen : basic_render;
    if (by_luid) {
        const LUID value = by_luid->desc.AdapterLuid;
        out += attempt(egl, chosen ? "luid" : "luid-basic-render", {kPlatformAngleType, kPlatformAngleTypeD3D11, kDeviceType, kDeviceTypeHardware,
            kLuidHigh, static_cast<EGLint>(value.HighPart), kLuidLow, static_cast<EGLint>(value.LowPart), kNone}, &value) + ",";
    }
    out += attempt(egl, "default-hardware", {kPlatformAngleType, kPlatformAngleTypeD3D11, kDeviceType, kDeviceTypeHardware, kNone}, nullptr) + ",";
    out += attempt(egl, "warp", {kPlatformAngleType, kPlatformAngleTypeD3D11, kDeviceType, kDeviceTypeWarp, kNone}, nullptr);
    return out + "]}";
}
}
