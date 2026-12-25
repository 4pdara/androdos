// SPDX-License-Identifier: Apache-2.0
// The environment an app sees: the one an Android 16 app process inherits
// from init and the zygote, never the Windows process environment.
//
// The app process's Windows environment block carries the engine's own host
// values (ANDROID_ROOT=. and ANDROID_DATA=../first for ART, ICU_DATA, the
// ANDRODOS_* switches, SystemRoot, the profile and temporary directories that
// Windows and WebView2 use). None of it reaches the app: System.getenv(),
// Os.getenv/setenv/unsetenv, ProcessEnvironment and the C libraries' environ
// and getenv (the original libc.so and the subset) all read this table, kept
// by AndroDosArtVm.dll (guest_environment.cpp). Its initial content is
// system/core's rootdir/init.environ.rc.in at android-16.0.0_r1, init's PATH
// (_PATH_DEFPATH in bionic's paths.h), init.rc's DOWNLOAD_CACHE, and the class
// paths derive_classpath exports, naming the boot jars this engine runs where
// a device has them.
#pragma once
#include <windows.h>
#include <cstring>

extern "C" {
// The app's environment: a null-terminated array of "NAME=value" strings
// (UTF-8). An array and its strings stay valid for the life of the process;
// a change publishes a new array.
char** AndroDosArtVmGuestEnviron();
// setenv (value non-null) or unsetenv (value null) in the app's environment,
// with POSIX's rules: 0, or EINVAL for an empty name or one with '='.
// On a device Java and native code share one C library. Here the original
// libc.so copies the table when it starts and keeps its own environ from then
// on, so a change goes to it too, and Os.getenv asks it first: an app that
// sets a variable in Java for its native code (or the other way) finds it.
int AndroDosArtVmGuestSetenv(const char* name,const char* value,int overwrite);
// getenv as Os.getenv needs it: the running original libc's value, else the table's.
const char* AndroDosArtVmGuestGetenv(const char* name);
// The process's working directory as native code set it (chdir), which a command started from Java
// begins in: its length, 0 for "/" (bionic_runtime.cpp).
size_t AndroDosArtVmGuestWorkingDirectory(char* out,size_t size);
}

namespace adr_guest_environment {
// The app's own C library (app_native.cpp). get returns false while it does not run.
struct Library {
    void (*set)(const char* name,const char* value,int overwrite);
    bool (*get)(const char* name,const char** value);
};
void use_library(const Library* library);
// The table from modules other than AndroDosArtVm.dll (libjavacore), through
// its exports. Without them the app sees an empty environment, never the
// Windows one.
struct Api {
    char** (*table)()=nullptr;
    int (*set)(const char*,const char*,int)=nullptr;
    const char* (*get)(const char*)=nullptr;
    size_t (*folder)(char*,size_t)=nullptr;
};
inline const Api& api() {
    static const Api value=[] {
        Api result;
        if(const HMODULE module=GetModuleHandleW(L"AndroDosArtVm.dll")) {
            result.table=reinterpret_cast<char** (*)()>(reinterpret_cast<void*>(GetProcAddress(module,"AndroDosArtVmGuestEnviron")));
            result.set=reinterpret_cast<int (*)(const char*,const char*,int)>(reinterpret_cast<void*>(GetProcAddress(module,"AndroDosArtVmGuestSetenv")));
            result.get=reinterpret_cast<const char* (*)(const char*)>(reinterpret_cast<void*>(GetProcAddress(module,"AndroDosArtVmGuestGetenv")));
            result.folder=reinterpret_cast<size_t (*)(char*,size_t)>(reinterpret_cast<void*>(GetProcAddress(module,"AndroDosArtVmGuestWorkingDirectory")));
        }
        return result;
    }();
    return value;
}
// The value of `name` in `environment`, or null.
inline const char* find(char** environment,const char* name) {
    if(!environment || !name)return nullptr;
    const size_t length=std::strlen(name);
    if(!length || std::strchr(name,'='))return nullptr;
    for(char** entry=environment;*entry;++entry)
        if(std::strncmp(*entry,name,length)==0 && (*entry)[length]=='=')return *entry+length+1;
    return nullptr;
}
}
