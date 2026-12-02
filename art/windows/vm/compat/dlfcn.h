#pragma once
// Hosted PE modules only. Android ELF JNI still requires the engine ABI bridge.
#define RTLD_LAZY 1
#define RTLD_NOW 2
#define RTLD_LOCAL 0
#define RTLD_GLOBAL 0x100
#define RTLD_NODELETE 0x1000
#define RTLD_DEFAULT ((void*)0)
typedef struct Dl_info { const char* dli_fname; void* dli_fbase; const char* dli_sname; void* dli_saddr; } Dl_info;
#ifdef __cplusplus
#define ANDRODOS_DL_NOEXCEPT noexcept
extern "C" {
#else
#define ANDRODOS_DL_NOEXCEPT
#endif
void* androdos_vm_dlopen(const char*, int) ANDRODOS_DL_NOEXCEPT;
int androdos_vm_dlclose(void*) ANDRODOS_DL_NOEXCEPT;
void* androdos_vm_dlsym(void*, const char*) ANDRODOS_DL_NOEXCEPT;
const char* androdos_vm_dlerror() ANDRODOS_DL_NOEXCEPT;
int androdos_vm_dladdr(const void*, Dl_info*) ANDRODOS_DL_NOEXCEPT;
#ifdef __cplusplus
}
#endif
#undef ANDRODOS_DL_NOEXCEPT
#define dlopen androdos_vm_dlopen
#define dlclose androdos_vm_dlclose
#define dlsym androdos_vm_dlsym
#define dlerror androdos_vm_dlerror
#define dladdr androdos_vm_dladdr
