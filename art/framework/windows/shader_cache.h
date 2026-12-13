// SPDX-License-Identifier: Apache-2.0
// A6 shader cache (art/framework/GPU-HOST.md "Shader cache"): Android's EGL
// blob cache (libEGL's egl_cache, EGL_ANDROID_blob_cache) for this process's
// ANGLE displays. ANGLE keeps each program it linked (with the Direct3D
// shaders it compiled for it) in the cache and takes it from there the next
// time the same program is linked, so a second launch does not compile them
// again.
//
// The file is the app's own: HardwareRenderer.setupDiskCache names it in
// the app's cache directory (ActivityThread.setupGraphicsSupport,
// com.android.opengl.shaders_cache), through the original HardwareRenderer
// JNI (windows-hardware-renderer-jni.patch) and egl_set_cache_filename. In a
// run-app process the engine names the app (ANDRODOS_APP_ID), so the same
// file is known before the app binds and the GPU self-check uses it too.
// The guest path is resolved in the app's guest file system (its /data is
// the app's own data directory inside its AppContainer), so no other app
// ever reads or writes it. Entries only live in memory until the file is
// known; the file is written when the cache changed (at most once a second,
// from the RenderThread) and at the end of the process.
#pragma once
#include <windows.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>
#include "guest_system_mount.hpp"
namespace androdos_gpu {
// EGL_ANDROID_blob_cache (sizes are EGLsizeiANDROID: 64 bits here).
using SetBlobFuncs=void (EGLAPIENTRY*)(EGLDisplay,EGLSetBlobFuncANDROID,EGLGetBlobFuncANDROID);
class ShaderCache {
public:
    static ShaderCache& get(){static ShaderCache* cache=new ShaderCache;return *cache;}  // process lifetime
    // The cache's guest file (an absolute guest path); loaded once named.
    void set_file(const std::string& guest) {
        std::lock_guard<std::mutex> hold(lock_);
        if(guest.empty() || guest==guest_ || guest.size()>1024 || guest[0]!='/')return;
        std::wstring host(guest.begin(),guest.end());
        // (Reported with the cache's statistics at the end of the process: the
        // self-check, which names it first, prints no line of its own.)
        if(adr_system_mount::translate(host)!=ERROR_SUCCESS){++unresolved_;return;}
        guest_=guest;host_=host;++files_;
        load_locked();
        if(dirty_)save_locked();
    }
    // The cache's file of a run-app process, before the app binds (the one
    // HardwareRenderer.setupDiskCache names: the app's data directory is its
    // device-protected one too).
    void set_file_from_app_id() {
        char id[256]{};const DWORD n=GetEnvironmentVariableA("ANDRODOS_APP_ID",id,sizeof(id));
        if(!n || n>=sizeof(id))return;
        for(DWORD i=0;i<n;++i){const char c=id[i];if(!((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='.' || c=='_'))return;}
        set_file(std::string("/data/user/0/")+id+"/cache/com.android.opengl.shaders_cache");
    }
    // Gives a display the cache (EGL_ANDROID_blob_cache), if it offers it.
    // entry: eglGetProcAddress("eglSetBlobCacheFuncsANDROID").
    template<typename Entry> bool attach(EGLDisplay display,const char* extensions,Entry entry) {
        const std::string padded=std::string(" ")+(extensions?extensions:"")+" ";
        if(padded.find(" EGL_ANDROID_blob_cache ")==std::string::npos || !entry)return false;
        auto set_funcs=reinterpret_cast<SetBlobFuncs>(entry);
        set_funcs(display,&ShaderCache::set_blob,&ShaderCache::get_blob);attached_.fetch_add(1);
        return true;
    }
    // At most once a second while it changes (RenderThread), and at the end.
    void maybe_save() {
        if(!dirty_flag_.load())return;
        const uint64_t now=GetTickCount64();if(now-changed_.load()<1000)return;
        std::lock_guard<std::mutex> hold(lock_);if(dirty_)save_locked();
    }
    void finish() {
        std::lock_guard<std::mutex> hold(lock_);
        if(dirty_)save_locked();
        std::fprintf(stderr,"ANDRODOS_GPU_SHADER_CACHE=stats file=%s named=%llu unresolved=%llu displays=%d entries=%zu bytes=%zu loaded=%zu lookups=%llu hits=%llu misses=%llu stores=%llu saved=%llu save_errors=%llu\n",
            guest_.empty()?"none":guest_.c_str(),static_cast<unsigned long long>(files_),static_cast<unsigned long long>(unresolved_),attached_.load(),entries_.size(),bytes_,loaded_,static_cast<unsigned long long>(lookups_),
            static_cast<unsigned long long>(hits_),static_cast<unsigned long long>(lookups_-hits_),static_cast<unsigned long long>(stores_),
            static_cast<unsigned long long>(saved_),static_cast<unsigned long long>(save_errors_));
        std::fflush(stderr);
    }
private:
    static constexpr size_t kMaxBytes=32u*1024*1024,kMaxEntry=4u*1024*1024;
    static constexpr uint32_t kMagic=0x43534441;  // 'ADSC'
    static constexpr uint32_t kVersion=1;
    std::mutex lock_;std::map<std::string,std::string> entries_;size_t bytes_=0,loaded_=0;
    std::string guest_;std::wstring host_;bool dirty_=false;
    std::atomic<bool> dirty_flag_{false};std::atomic<uint64_t> changed_{0};std::atomic<int> attached_{0};
    uint64_t lookups_=0,hits_=0,stores_=0,saved_=0,save_errors_=0,files_=0,unresolved_=0;
    static uint64_t fnv(const unsigned char* data,size_t size,uint64_t hash=1469598103934665603ull) {
        for(size_t i=0;i<size;++i){hash^=data[i];hash*=1099511628211ull;}
        return hash;
    }
    static void set_blob(const void* key,EGLsizeiANDROID key_size,const void* value,EGLsizeiANDROID value_size) {
        if(!key || !value || key_size<=0 || value_size<=0 || static_cast<size_t>(value_size)>kMaxEntry)return;
        auto& c=get();std::lock_guard<std::mutex> hold(c.lock_);
        std::string k(static_cast<const char*>(key),static_cast<size_t>(key_size));
        auto it=c.entries_.find(k);
        if(it!=c.entries_.end()){c.bytes_-=it->first.size()+it->second.size();c.entries_.erase(it);}
        if(c.bytes_+k.size()+static_cast<size_t>(value_size)>kMaxBytes)return;  // full: ANGLE compiles as without a cache
        c.bytes_+=k.size()+static_cast<size_t>(value_size);
        c.entries_.emplace(std::move(k),std::string(static_cast<const char*>(value),static_cast<size_t>(value_size)));
        ++c.stores_;c.dirty_=true;c.dirty_flag_.store(true);c.changed_.store(GetTickCount64());
    }
    // ANGLE asks for the size first (value_size 0), then for the value.
    static EGLsizeiANDROID get_blob(const void* key,EGLsizeiANDROID key_size,void* value,EGLsizeiANDROID value_size) {
        if(!key || key_size<=0)return 0;
        auto& c=get();std::lock_guard<std::mutex> hold(c.lock_);
        auto it=c.entries_.find(std::string(static_cast<const char*>(key),static_cast<size_t>(key_size)));
        if(value_size<=0 || !value){++c.lookups_;if(it!=c.entries_.end())++c.hits_;}
        if(it==c.entries_.end())return 0;
        const auto size=static_cast<EGLsizeiANDROID>(it->second.size());
        if(value && value_size>=size)std::memcpy(value,it->second.data(),it->second.size());
        return size;
    }
    // File: magic, version, count, then key size, value size, key, value per
    // entry, then the FNV-1a hash of everything before it. A file that does
    // not check out is ignored (and replaced at the next save).
    void load_locked() {
        HANDLE file=CreateFileW(host_.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)return;
        LARGE_INTEGER size{};std::vector<unsigned char> data;
        if(GetFileSizeEx(file,&size) && size.QuadPart>=20 && size.QuadPart<=static_cast<LONGLONG>(kMaxBytes+(1u<<20))) {
            data.resize(static_cast<size_t>(size.QuadPart));DWORD read=0;
            if(!ReadFile(file,data.data(),static_cast<DWORD>(data.size()),&read,nullptr) || read!=data.size())data.clear();
        }
        CloseHandle(file);
        if(data.size()<20)return;
        auto u32=[&](size_t at){uint32_t v;std::memcpy(&v,data.data()+at,4);return v;};
        uint64_t stored;std::memcpy(&stored,data.data()+data.size()-8,8);
        if(u32(0)!=kMagic || u32(4)!=kVersion || fnv(data.data(),data.size()-8)!=stored)return;
        size_t at=12;const uint32_t count=u32(8);
        for(uint32_t i=0;i<count;++i) {
            if(at+8>data.size()-8)return;
            const size_t k=u32(at),v=u32(at+4);at+=8;
            if(!k || !v || k+v>data.size()-8-at)return;
            std::string key(reinterpret_cast<const char*>(data.data()+at),k),value(reinterpret_cast<const char*>(data.data()+at+k),v);at+=k+v;
            if(entries_.count(key) || bytes_+k+v>kMaxBytes)continue;  // what this process stored wins
            bytes_+=k+v;entries_.emplace(std::move(key),std::move(value));++loaded_;
        }
    }
    void save_locked() {
        dirty_=false;dirty_flag_.store(false);
        if(host_.empty())return;
        std::vector<unsigned char> data(12);
        auto put32=[&](uint32_t v){const size_t at=data.size();data.resize(at+4);std::memcpy(data.data()+at,&v,4);};
        std::memcpy(data.data(),&kMagic,4);std::memcpy(data.data()+4,&kVersion,4);
        const uint32_t count=static_cast<uint32_t>(entries_.size());std::memcpy(data.data()+8,&count,4);
        for(const auto& [key,value]:entries_) {
            put32(static_cast<uint32_t>(key.size()));put32(static_cast<uint32_t>(value.size()));
            data.insert(data.end(),key.begin(),key.end());data.insert(data.end(),value.begin(),value.end());
        }
        const uint64_t hash=fnv(data.data(),data.size());const size_t at=data.size();data.resize(at+8);std::memcpy(data.data()+at,&hash,8);
        const std::wstring temporary=host_+L".tmp";
        HANDLE file=CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE && GetLastError()==ERROR_PATH_NOT_FOUND) {
            // The app's cache directory, made as Context.getCacheDir makes it
            // (its data directory exists: the guest path resolved inside it).
            const auto at=host_.find_last_of(L'\\');
            if(at!=std::wstring::npos && CreateDirectoryW(host_.substr(0,at).c_str(),nullptr))
                file=CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        }
        if(file==INVALID_HANDLE_VALUE){++save_errors_;return;}
        DWORD written=0;const bool ok=WriteFile(file,data.data(),static_cast<DWORD>(data.size()),&written,nullptr) && written==data.size();
        CloseHandle(file);
        if(!ok || !MoveFileExW(temporary.c_str(),host_.c_str(),MOVEFILE_REPLACE_EXISTING)){DeleteFileW(temporary.c_str());++save_errors_;return;}
        ++saved_;
    }
};
}
