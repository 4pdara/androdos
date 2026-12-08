// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// A4 Windows probe (art/windows/NDK-HOST.md, "Original libc.so"): the app
// ELF loader and the bionic runtime (art/windows/java/app_native.cpp,
// bionic_runtime.cpp) outside ART: loads the fixture's libfixturelibc.so over
// the original libc.so staged in .\system\lib64 (the working directory plays
// the runtime directory, ANDROID_DATA the app's data directory), calls its
// C library suite and prints the result line and the full text. CI runs it on
// Windows 2022 and 2025, under full page heap and, built with AddressSanitizer,
// once more (.github/workflows/bionic-libc-windows.yml).
// Usage: elf-libc-probe LIBRARY GUEST_DIRECTORY
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" void* AndroDosAppElfOpen(const wchar_t* path,char* error,size_t error_size) noexcept;
extern "C" void* AndroDosAppElfSymbol(void* handle,const char* name) noexcept;
extern "C" void AndroDosAppElfEnterThread() noexcept;

int wmain(int argc,wchar_t** argv) {
    if(argc!=3){std::fprintf(stderr,"usage: elf-libc-probe LIBRARY GUEST_DIRECTORY\n");return 2;}
    char error[1024]="";
    void* library=AndroDosAppElfOpen(argv[1],error,sizeof error);
    if(!library){std::fprintf(stderr,"PROBE load failed: %s\n",error);return 1;}
    using Suite=char* (__attribute__((sysv_abi))*)(const char*,char**);
    auto suite=reinterpret_cast<Suite>(AndroDosAppElfSymbol(library,"fixture_libc_text"));
    if(!suite){std::fprintf(stderr,"PROBE fixture_libc_text not found\n");return 1;}
    char directory[1024];
    if(!WideCharToMultiByte(CP_UTF8,0,argv[2],-1,directory,sizeof directory,nullptr,nullptr))return 1;
    // A second thread runs it as well, as a Java thread would (attached on entry).
    struct Run {Suite suite;const char* dir;char* result=nullptr;char* full=nullptr;} second{suite,directory};
    char* result=nullptr;char* full=suite(directory,&result);
    std::printf("RESULT %s\n%s",result?result:"(null)",full?full:"");
    std::fflush(stdout);
    // The library's own entry point from another Windows thread.
    HANDLE thread=CreateThread(nullptr,0,[](void* p)->DWORD{AndroDosAppElfEnterThread();auto* r=static_cast<Run*>(p);r->full=r->suite(r->dir,&r->result);return 0;},&second,0,nullptr);
    WaitForSingleObject(thread,INFINITE);CloseHandle(thread);
    const bool same=second.result && result && std::strcmp(second.result,result)==0;
    std::fprintf(stderr,"PROBE second thread result %s%s%s\n",same?"identical":"DIFFERENT: ",same?"":(second.result?second.result:"(null)"),"");
    return same?0:3;
}
