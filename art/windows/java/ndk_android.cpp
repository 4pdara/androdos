// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libandroid.so's functions beyond assets, loopers, windows and input
// (app_native.cpp, framework_native_activity.cpp): what the original
// frameworks/base native/android answers on a device in this state. Every
// function here is called by the app's System V code.
#include "ndk_symbols.h"
#include <cstdint>
#include <cstring>
#define SYSV __attribute__((sysv_abi))

namespace {
// ATrace_*: a device where nobody records a trace. The original (trace.cpp over
// libcutils) asks whether the app's tag is enabled first, and does nothing
// when it is not.
SYSV bool trace_enabled(){return false;}
SYSV void trace_begin(const char*){}
SYSV void trace_end(){}
SYSV void trace_async(const char*,int32_t){}
SYSV void trace_counter(const char*,int64_t){}

struct Entry {const char* name;void* address;};
#define ENTRY(name,function) {name,reinterpret_cast<void*>(&function)}
const Entry kEntries[]={
    ENTRY("ATrace_isEnabled",trace_enabled),ENTRY("ATrace_beginSection",trace_begin),ENTRY("ATrace_endSection",trace_end),
    ENTRY("ATrace_beginAsyncSection",trace_async),ENTRY("ATrace_endAsyncSection",trace_async),ENTRY("ATrace_setCounter",trace_counter),
};
#undef ENTRY
}

void* AndroDosNdkSymbol(const char* name) noexcept {
    if(!name)return nullptr;
    for(const auto& entry:kEntries)if(std::strcmp(entry.name,name)==0)return entry.address;
    return nullptr;
}
