#include <windows.h>
#include <atomic>
#include <cstdio>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <cutils/trace.h>
#include "android_runtime/AndroidRuntime.h"
#include "guest_system_mount.hpp"

namespace {
std::atomic<JavaVM*> resource_vm{nullptr};
// This build links AOSP's trace-host.cpp: there is no tracing collector and
// its enabled-tag set is empty. Query that backend rather than enabling a
// nonexistent Android tracefs service or replacing managed Trace methods.
jboolean trace_tag_enabled(jlong tag) {
    return atrace_is_tag_enabled(static_cast<uint64_t>(tag)) ? JNI_TRUE : JNI_FALSE;
}
JNINativeMethod trace_methods[]={
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeIsTagEnabled","(J)Z",trace_tag_enabled)
};
bool contained() {
    HANDLE token=nullptr;if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))return false;
    DWORD value=0,received=0;
    const bool okay=GetTokenInformation(token,TokenIsAppContainer,&value,sizeof(value),&received)!=FALSE;
    CloseHandle(token);return okay && value==1;
}
}
bool AndroDosResourceIsContained() { return contained(); }
bool AndroDosInstallResourceDiagnostics();
#if defined(ANDRODOS_CPU_GRAPHICS)
bool AndroDosCheckCpuRaster();
bool AndroDosRegisterGeometry(JNIEnv*);
#endif
#if defined(ANDRODOS_HWUI_CPU)
bool AndroDosCheckHwuiRaster();
#endif
#if defined(ANDRODOS_GPU)
bool AndroDosCheckGpu();
#endif
namespace android {
int register_android_content_res_ApkAssets(JNIEnv*);
int register_android_content_AssetManager(JNIEnv*);
int register_android_content_StringBlock(JNIEnv*);
int register_android_content_XmlBlock(JNIEnv*);
JNIEnv* AndroidRuntime::getJNIEnv() {
    auto vm=resource_vm.load(std::memory_order_acquire);if(!vm)return nullptr;
    JNIEnv* env=nullptr;
    return vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)==JNI_OK ? env : nullptr;
}
}
#if defined(ANDRODOS_SQLITE)
bool AndroDosRegisterSqlite(JNIEnv*);
#endif
#if defined(ANDRODOS_MEDIA)
bool AndroDosRegisterAudio(JNIEnv*);
#endif
extern "C" __declspec(dllexport) int AndroDosRegisterFrameworkResources(JNIEnv* env) {
    if(!env || !contained())return 64;
    if(adr_system_mount::initialize())return 1;
    if(!AndroDosInstallResourceDiagnostics())return 1;
#if defined(ANDRODOS_CPU_GRAPHICS)
    if(!AndroDosCheckCpuRaster())return 1;
#endif
#if defined(ANDRODOS_HWUI_CPU)
    if(!AndroDosCheckHwuiRaster())return 1;
#endif
#if defined(ANDRODOS_GPU)
    // A5 milestone 3: selects the renderer (automatic, or ANDRODOS_GPU=0|1|warp)
    // and prints ANDRODOS_GPU_SELECT; false only for an explicit request it cannot meet.
    if(!AndroDosCheckGpu())return 1;
#else
    std::fputs("ANDRODOS_GPU_SELECT=cpu reason=no-gpu-build adapter=none\n",stderr);std::fflush(stderr);
#endif
    JavaVM* vm=nullptr;if(env->GetJavaVM(&vm)!=JNI_OK || !vm)return 1;
    JavaVM* expected=nullptr;
    if(!resource_vm.compare_exchange_strong(expected,vm) && expected!=vm)return 1;
#if defined(ANDRODOS_CPU_GRAPHICS)
    if(!AndroDosRegisterGeometry(env))return 1;
#endif
    auto trace=env->FindClass("android/os/Trace");if(!trace)return 1;
    const bool trace_bound=env->RegisterNatives(trace,trace_methods,1)==JNI_OK;
    env->DeleteLocalRef(trace);if(!trace_bound || env->ExceptionCheck())return 1;
    if(android::register_android_content_StringBlock(env)!=JNI_OK || env->ExceptionCheck())return 1;
    if(android::register_android_content_res_ApkAssets(env)!=JNI_OK || env->ExceptionCheck())return 1;
    if(android::register_android_content_AssetManager(env)!=JNI_OK || env->ExceptionCheck())return 1;
    if(android::register_android_content_XmlBlock(env)!=JNI_OK || env->ExceptionCheck())return 1;
#if defined(ANDRODOS_SQLITE)
    // A3: original SQLite JNI (sqlite_runtime.cpp).
    if(!AndroDosRegisterSqlite(env))return 1;
#endif
#if defined(ANDRODOS_MEDIA)
    // Media host: the original AudioTrack JNI over the host audio server (audio_runtime.cpp).
    if(!AndroDosRegisterAudio(env))return 1;
#endif
    return 0;
}
extern "C" __declspec(dllexport) void AndroDosClearFrameworkResourceVm() {
    resource_vm.store(nullptr,std::memory_order_release);
}
