#include "compat/dlfcn.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include "../java/guest_system_mount.hpp"

namespace {
thread_local std::array<char,512> error_text{};
thread_local bool error_pending=false;
// Trivially destructible (emulated TLS may free a thread_local's storage
// before its destructor runs at thread exit).
thread_local std::array<char,8192> address_path{};
void fail(const char* operation,DWORD code) noexcept {
    std::snprintf(error_text.data(),error_text.size(),"Windows ART loader: %s (error %lu)",operation,code);
    error_pending=true;
}
struct NativeReference {
    HMODULE value;
    ~NativeReference(){if(value)FreeLibrary(value);}
    NativeReference(const NativeReference&)=delete;
    NativeReference& operator=(const NativeReference&)=delete;
    explicit NativeReference(HMODULE v):value(v){}
};
// A4 (art/windows/NDK-HOST.md): an app's own ELF libraries, loaded by the
// app native loader linked into the same module (weak: probes without it).
extern "C" void* AndroDosAppElfOpen(const wchar_t*,char*,size_t) noexcept __attribute__((weak));
extern "C" void* AndroDosAppElfSymbol(void*,const char*) noexcept __attribute__((weak));
struct Image {
    HMODULE module;
    void* elf=nullptr;  // an app ELF library: stays loaded for the process
    bool global=false,pinned=false;
    explicit Image(HMODULE v):module(v){}
    ~Image(){if(module)FreeLibrary(module);}
};
// Reads the first four bytes. The file is opened sharing read, write and
// delete, as the guest's own opens are: a library the app (SoLoader) has just
// unpacked can still be open for writing in the app, and a Linux loader reads
// it regardless. Returns false with *error set when the file cannot be read.
bool elf_file(const std::wstring& path,DWORD* error) {
    *error=ERROR_SUCCESS;
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE){*error=GetLastError();return false;}
    unsigned char magic[4]{};DWORD read=0;
    const bool elf=ReadFile(file,magic,4,&read,nullptr) && read==4 && magic[0]==0x7f && magic[1]=='E' && magic[2]=='L' && magic[3]=='F';
    CloseHandle(file);return elf;
}
struct Handle { std::shared_ptr<Image> image; bool scope; };
struct Registry {
    std::mutex lock;
    std::unordered_map<void*,std::shared_ptr<Handle>> handles;
    std::unordered_map<HMODULE,std::weak_ptr<Image>> images;
    std::vector<std::weak_ptr<Image>> globals;
    std::vector<std::shared_ptr<Image>> retained;
};
Registry& registry(){static auto* state=new Registry;return *state;}
std::wstring widen(const char* text) {
    const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,nullptr,0);
    if(count<=0 || count>32768)return {};
    std::wstring result(static_cast<size_t>(count),L'\0');
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,result.data(),count))return {};
    result.resize(static_cast<size_t>(count)-1);return result;
}
std::wstring module_path(HMODULE module) {
    std::wstring path(32768,L'\0');
    const auto count=GetModuleFileNameW(module,path.data(),static_cast<DWORD>(path.size()));
    if(count==0 || count>=path.size())return {};
    path.resize(count);return path;
}
// Android framework JNI libraries whose natives the Windows engine implements
// and registers in-process (art/windows/java). System.loadLibrary of one of
// these exact names binds to the engine module itself; no file is opened. The
// engine module exports no JNI_OnLoad, so loading runs no initializer.
// libwebviewchromium_loader.so: WebViewLibraryLoader's natives
// (art/windows/java/framework_webview.cpp), loaded by the zygote's
// WebViewFactory.prepareWebViewInZygote.
// librs_jni.so: android.renderscript.RenderScript's natives, loaded by the
// class itself (art/framework/windows/renderscript.cpp).
constexpr const wchar_t* kEngineLibraries[]={L"libstats_jni.so",L"libframework-connectivity-tiramisu-jni.so",L"libwebviewchromium_loader.so",L"librs_jni.so"};
bool engine_library(const std::wstring& name) {
    for(const auto* library:kEngineLibraries)if(name==library)return true;
    return false;
}
// The runtime's own JNI libraries, which the boot class loader loads by bare
// name from the runtime directory (Runtime::InitNativeMethods). ART closes
// them when the VM is destroyed (JavaVMExt::~JavaVMExt ->
// UnloadBootNativeLibraries), but daemon threads may still be running inside
// their natives then: ThreadList::SuspendAllDaemonThreadsForShutdown leaves a
// thread in native code running (for example a daemon blocked in
// getaddrinfo), and it returns into the library's code afterwards. On
// Android an app process never unloads them (it is killed); here they stay
// loaded for the process, as RTLD_NODELETE images do. Other libraries keep
// ordinary dlclose semantics.
constexpr const wchar_t* kRuntimeLibraries[]={L"libjavacore.so",L"libopenjdk.so",L"libicu_jni.so"};
bool runtime_library(const std::wstring& name) {
    for(const auto* library:kRuntimeLibraries)if(name==library)return true;
    return false;
}
bool absolute(const std::wstring& path) {
    return (path.size()>=3 && ((path[0]>=L'A' && path[0]<=L'Z') || (path[0]>=L'a' && path[0]<=L'z')) &&
            path[1]==L':' && (path[2]==L'\\' || path[2]==L'/')) ||
           (path.size()>=3 && path[0]==L'\\' && path[1]==L'\\');
}
HMODULE owner_reference() {
    HMODULE owner=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
          reinterpret_cast<LPCWSTR>(&androdos_vm_dlopen),&owner))return nullptr;
    return owner;
}
std::vector<std::shared_ptr<Image>> global_images() {
    auto& state=registry();std::vector<std::shared_ptr<Image>> result;
    std::shared_ptr<Image> acquired;
    {std::lock_guard lock(state.lock);
     for(auto it=state.globals.begin();it!=state.globals.end();) {
        acquired=it->lock();
        if(acquired){result.push_back(acquired);acquired.reset();++it;}
        else it=state.globals.erase(it);
     }}
    return result;
}
void* symbol(HMODULE module,const char* name) {
    return reinterpret_cast<void*>(GetProcAddress(module,name));
}
void* lookup_scope(HMODULE owner,const char* name) {
    if(void* value=symbol(GetModuleHandleW(nullptr),name))return value;
    if(void* value=symbol(owner,name))return value;
    for(const auto& image:global_images())if(void* value=symbol(image->module,name))return value;
    return nullptr;
}
}
extern "C" void* androdos_vm_dlopen(const char* name,int flags) noexcept {
    constexpr int allowed=RTLD_LAZY|RTLD_NOW|RTLD_GLOBAL|RTLD_NODELETE;
    const int binding=flags&(RTLD_LAZY|RTLD_NOW);
    if((flags&~allowed) || (binding!=RTLD_LAZY && binding!=RTLD_NOW)) {
        fail("unsupported binding flags",ERROR_INVALID_PARAMETER);return nullptr;
    }
    try {
        NativeReference native(nullptr);
        bool keep=false;  // a runtime library: stays loaded for the process
        if(name==nullptr)native.value=owner_reference();
        else {
            auto path=widen(name);
            if(path.empty()){fail("invalid UTF-8 module path",ERROR_INVALID_NAME);return nullptr;}
            if(engine_library(path)) {
                native.value=owner_reference();
                if(!native.value){fail("find owner module",GetLastError());return nullptr;}
            } else if(!path.empty() && (path[0]==L'/' || path[0]==L'\\') && !(path.size()>1 && (path[1]==L'/' || path[1]==L'\\'))) {
                // A guest path (the app's nativeLibraryDir under /data):
                // resolved through the same mounts as the app's files; a
                // rooted path outside every mount (the runtime's own files,
                // the drive's root) is never loaded.
                bool mounted=false;
                if(adr_system_mount::translate(path,&mounted)!=ERROR_SUCCESS || !mounted) {
                    fail("guest module path outside the mounts",ERROR_INVALID_NAME);return nullptr;
                }
            } else if(!absolute(path)) {
                if(path.find_first_of(L"/\\:")!=std::wstring::npos || path==L"." || path==L"..") {
                    std::snprintf(error_text.data(),error_text.size(),"Windows ART loader: relative module paths are unsupported: %s",name);
                    error_pending=true;return nullptr;
                }
                keep=runtime_library(path);
                NativeReference owner(owner_reference());
                if(!owner.value){fail("find owner module",GetLastError());return nullptr;}
                auto directory=module_path(owner.value);
                const auto slash=directory.find_last_of(L"\\/");
                if(slash==std::wstring::npos){fail("find owner directory",ERROR_INVALID_NAME);return nullptr;}
                path=directory.substr(0,slash+1)+path;
            }
            if(!native.value) {
                const DWORD attributes=GetFileAttributesW(path.c_str());
                if(attributes==INVALID_FILE_ATTRIBUTES || (attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))) {
                    fail("module is missing or not a regular file",ERROR_FILE_NOT_FOUND);return nullptr;
                }
                DWORD read_error=ERROR_SUCCESS;
                const bool elf=elf_file(path,&read_error);
                if(read_error!=ERROR_SUCCESS){fail("read module header",read_error);return nullptr;}
                if(elf) {
                    if(!AndroDosAppElfOpen){fail("app ELF libraries are not supported here",ERROR_NOT_SUPPORTED);return nullptr;}
                    char reason[384]{};
                    void* elf=AndroDosAppElfOpen(path.c_str(),reason,sizeof(reason));
                    if(!elf) {
                        std::snprintf(error_text.data(),error_text.size(),"Windows ART loader: app ELF library: %s",reason);
                        error_pending=true;return nullptr;
                    }
                    auto image=std::make_shared<Image>(nullptr);image->elf=elf;image->pinned=true;
                    auto handle=std::make_shared<Handle>();handle->image=image;handle->scope=false;
                    auto& state=registry();
                    std::lock_guard lock(state.lock);
                    if(state.handles.size()>=512){fail("module handle limit",ERROR_NOT_ENOUGH_MEMORY);return nullptr;}
                    state.retained.push_back(image);state.handles.emplace(handle.get(),handle);
                    return handle.get();
                }
                native.value=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
            }
        }
        if(!native.value){fail("load PE module",GetLastError());return nullptr;}
        // Never hold the registry lock while Windows loads/unloads a DLL.
        const auto module=native.value;
        auto loaded=std::make_shared<Image>(module);
        native.value=nullptr;
        auto handle=std::make_shared<Handle>();
        auto& state=registry();
        std::shared_ptr<Image> image;
        {
            std::lock_guard lock(state.lock);
            if(state.handles.size()>=512){fail("module handle limit",ERROR_NOT_ENOUGH_MEMORY);return nullptr;}
            auto& weak=state.images[module];
            image=weak.lock();
            if(!image){image=loaded;weak=image;}
            const bool nodelete=(flags&RTLD_NODELETE) || keep;
            if(nodelete && !image->pinned && state.retained.size()>=512) {
                fail("retained image limit",ERROR_NOT_ENOUGH_MEMORY);return nullptr;
            }
            handle->image=image;handle->scope=name==nullptr;
            const bool promote=(flags&RTLD_GLOBAL) && !image->global;
            const bool retain=nodelete && !image->pinned;
            if(promote)state.globals.reserve(state.globals.size()+1);
            if(retain)state.retained.reserve(state.retained.size()+1);
            state.handles.emplace(handle.get(),handle);
            if(promote) {
                state.globals.erase(std::remove_if(state.globals.begin(),state.globals.end(),
                                      [](const auto& value){return value.expired();}),state.globals.end());
                state.globals.push_back(image);image->global=true;
            }
            if(retain){state.retained.push_back(image);image->pinned=true;}
            if(state.images.size()>1024) {
                for(auto it=state.images.begin();it!=state.images.end();)
                    if(it->second.expired())it=state.images.erase(it);else ++it;
            }
        }
        return handle.get();
    } catch(...) {fail("allocate module state",ERROR_NOT_ENOUGH_MEMORY);return nullptr;}
}
extern "C" int androdos_vm_dlclose(void* opaque) noexcept {
    try {
        std::shared_ptr<Handle> held;auto& state=registry();
        {std::lock_guard lock(state.lock);auto it=state.handles.find(opaque);
         if(it==state.handles.end()){fail("invalid module handle",ERROR_INVALID_HANDLE);return -1;}
         held=std::move(it->second);state.handles.erase(it);}
        return 0;
    } catch(...) {fail("close module state",ERROR_NOT_ENOUGH_MEMORY);return -1;}
}
extern "C" void* androdos_vm_dlsym(void* opaque,const char* name) noexcept {
    if(!name || !*name){fail("invalid symbol name",ERROR_INVALID_PARAMETER);return nullptr;}
    try {
        void* value=nullptr;
        if(opaque==RTLD_DEFAULT) {
            NativeReference owner(owner_reference());
            if(!owner.value){fail("find scope owner",GetLastError());return nullptr;}
            value=lookup_scope(owner.value,name);
        } else {
            std::shared_ptr<Handle> held;auto& state=registry();
            {std::lock_guard lock(state.lock);auto it=state.handles.find(opaque);
             if(it==state.handles.end()){fail("invalid symbol handle",ERROR_INVALID_HANDLE);return nullptr;}
             held=it->second;}
            if(held->image->elf)value=AndroDosAppElfSymbol?AndroDosAppElfSymbol(held->image->elf,name):nullptr;
            else value=held->scope ? lookup_scope(held->image->module,name) : symbol(held->image->module,name);
        }
        if(!value)fail("symbol not exported",ERROR_PROC_NOT_FOUND);
        return value;
    } catch(...) {fail("lookup module state",ERROR_NOT_ENOUGH_MEMORY);return nullptr;}
}
extern "C" const char* androdos_vm_dlerror() noexcept {
    if(!error_pending)return nullptr;
    error_pending=false;return error_text.data();
}
extern "C" int androdos_vm_dladdr(const void* address,Dl_info* result) noexcept {
    if(!address || !result){fail("invalid address query",ERROR_INVALID_PARAMETER);return 0;}
    try {
        NativeReference module(nullptr);
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                              reinterpret_cast<LPCWSTR>(address),&module.value)) {
            fail("address has no loaded PE module",GetLastError());return 0;
        }
        auto path=module_path(module.value);
        if(path.empty()){fail("module filename unavailable",GetLastError());return 0;}
        const int bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,path.c_str(),-1,nullptr,0,nullptr,nullptr);
        if(bytes<=0){fail("encode module filename",GetLastError());return 0;}
        if(static_cast<size_t>(bytes)>address_path.size()){fail("module filename too long",ERROR_FILENAME_EXCED_RANGE);return 0;}
        if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,path.c_str(),-1,address_path.data(),bytes,nullptr,nullptr)) {
            fail("encode module filename",GetLastError());return 0;
        }
        *result={address_path.data(),module.value,nullptr,nullptr};return 1;
    } catch(...) {fail("allocate address query",ERROR_NOT_ENOUGH_MEMORY);return 0;}
}
