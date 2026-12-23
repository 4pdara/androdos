// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The NDK system libraries' functions that live outside app_native.cpp
// (art/windows/NDK-HOST.md, "The rest of the NDK's system libraries"). An app
// library's import binds to what these give, or to the loud stub on null.
#pragma once
#include <cstddef>
#include <cstring>
// libandroid.so, libnativewindow.so and libjnigraphics.so: the System V entry point of `name`,
// or null.
void* AndroDosNdkSymbol(const char* name) noexcept;
// liblog.so's (its va_list functions are app_native.cpp's); a message for the app's logger; and
// __android_log_assert's end: the message, the app's aborter, the end of the process.
void* AndroDosNdkLogSymbol(const char* name) noexcept;
int AndroDosNdkLog(int buffer,int priority,const char* tag,const char* text);
void AndroDosNdkLogAbort(const char* tag,const char* text);
// The other system libraries, by name: a handle, or null for one that is not here; and the address
// of a function or a variable of it, or null.
const void* AndroDosNdkLibrary(const char* name) noexcept;
bool AndroDosNdkIsLibrary(const void* library) noexcept;
void* AndroDosNdkLibrarySymbol(const void* library,const char* name) noexcept;

// One source file's functions.
struct AdrNdkEntry {const char* name;void* address;};
#define ADR_NDK_ENTRY(name,function) {name,reinterpret_cast<void*>(&function)}
template<size_t N> void* AdrNdkFind(const AdrNdkEntry (&entries)[N],const char* name) noexcept {
    for(const auto& entry:entries)if(std::strcmp(entry.name,name)==0)return entry.address;
    return nullptr;
}
void* AndroDosNdkNetSymbol(const char* name) noexcept;  // ndk_net.cpp: multinetwork.h
void* AndroDosNdkBufferSymbol(const char* name) noexcept;  // ndk_buffer.cpp: hardware_buffer.h
void* AndroDosNdkSurfaceControlSymbol(const char* name) noexcept;  // ndk_surface_control.cpp: surface_control.h
bool AndroDosNdkImportOnly(const char* name) noexcept;  // a function an import binds to and dlsym does not find
void* AndroDosNdkSyncSymbol(const char* name) noexcept;  // ndk_log.cpp: libsync.so
void* AndroDosNdkHelperSymbol(const char* name) noexcept;  // ndk_log.cpp: libnativehelper.so
