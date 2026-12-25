// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// elf-libc-probe's mode "ndk": tests/arm32/ndkfixture.c over the stand-ins of ndk_host.cpp, which is
// AndroDosFrameworkResources.dll beside the probe. Both sides' texts are compared.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <string>
#include "../../art/windows/java/guest_arm32.hpp"
extern "C" void* AndroDosAppElfOpen(const wchar_t* path,char* error,size_t error_size) noexcept;
extern "C" void* AndroDosAppElfSymbol(void* handle,const char* name) noexcept;
namespace {
const char app[]=
#include "ndk_expected_app.inc"
;
const char host[]=
#include "ndk_expected_host.inc"
;
}  // namespace
int ndk_check(const wchar_t* path) {
    HMODULE resources=LoadLibraryW(L"AndroDosFrameworkResources.dll");
    const auto object=reinterpret_cast<void* (*)(int)>(GetProcAddress(resources,"stand_in"));const auto seen=reinterpret_cast<const char* (*)()>(GetProcAddress(resources,"stand_in_text"));
    if(!object || !seen){std::fprintf(stderr,"PROBE ndk: no stand-in\n");return 1;}
    char error[1024]="";void* library=AndroDosAppElfOpen(path,error,sizeof error);if(!library){std::fprintf(stderr,"PROBE load failed: %s\n",error);return 1;}
    using Check=const char* (__attribute__((sysv_abi))*)(void*,void*);
    const auto check=reinterpret_cast<Check>(adr_arm32::host_pointer(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(AndroDosAppElfSymbol(library,"ndk_check"))),"poo"));
    if(!check){std::fprintf(stderr,"PROBE ndk: no function\n");return 1;}
    const std::string got=check(object(12),object(13)),there=seen();
    std::printf("%s--- the host's side\n%s",got.c_str(),there.c_str());
    const bool good=got==app && there==host;std::fprintf(stderr,"PROBE ndk %s\n",good?"passed":"DIFFERENT");
    return good?0:3;
}
