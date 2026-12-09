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
int AndroDosArtVmGuestSetenv(const char* name,const char* value,int overwrite);
}

namespace adr_guest_environment {
// The table from modules other than AndroDosArtVm.dll (libjavacore), through
// its exports. Without them the app sees an empty environment, never the
// Windows one.
struct Api {
    char** (*table)()=nullptr;
    int (*set)(const char*,const char*,int)=nullptr;
};
inline const Api& api() {
    static const Api value=[] {
        Api result;
        if(const HMODULE module=GetModuleHandleW(L"AndroDosArtVm.dll")) {
            result.table=reinterpret_cast<char** (*)()>(reinterpret_cast<void*>(GetProcAddress(module,"AndroDosArtVmGuestEnviron")));
            result.set=reinterpret_cast<int (*)(const char*,const char*,int)>(reinterpret_cast<void*>(GetProcAddress(module,"AndroDosArtVmGuestSetenv")));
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
