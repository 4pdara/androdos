#pragma once
// Private facade for the single original palette dlopen call, not a general
// POSIX dynamic linker. Global lookup is supplied by the AOSP client itself.
constexpr int RTLD_NOW = 2, RTLD_GLOBAL = 0x100, RTLD_NODELETE = 0x1000;
extern "C" void* androdos_palette_dlopen(const char*, int) noexcept;
extern "C" void* androdos_palette_dlsym(void*, const char*) noexcept;
extern "C" const char* androdos_palette_dlerror() noexcept;
#define dlopen androdos_palette_dlopen
#define dlsym androdos_palette_dlsym
#define dlerror androdos_palette_dlerror
