#include <windows.h>
#include <io.h>
#include <atomic>
#include <cstdint>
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
// Asset file descriptors (AssetManager.openFd, openNonAssetFd; the
// ReturnParcelFileDescriptor of android_util_AssetManager.cpp,
// windows-resource-jni.patch): androidfw opens the APK with the C runtime, as
// on a device; a FileDescriptor holds libcore's numbers
// (art/windows/java/owned_files.cpp), so the C runtime descriptor's file is
// given to that table, read-only. The C runtime descriptor is closed in every
// case; -1 when libcore cannot take the file. (In namespace android, where
// the patched JNI declares it.)
namespace android {
int AndroDosAdoptAssetDescriptor(int descriptor) {
    using Adopt=jint (*)(HANDLE);
    static const Adopt adopt=[] {
        HMODULE javacore=GetModuleHandleW(L"libjavacore.so");
        return javacore?reinterpret_cast<Adopt>(GetProcAddress(javacore,"AndroDosGuestAdoptReadOnlyFile")):nullptr;
    }();
    const intptr_t handle=_get_osfhandle(descriptor);
    HANDLE copy=nullptr;
    const bool duplicated=handle!=-1 && DuplicateHandle(GetCurrentProcess(),reinterpret_cast<HANDLE>(handle),GetCurrentProcess(),&copy,0,FALSE,DUPLICATE_SAME_ACCESS);
    _close(descriptor);
    if(!duplicated)return -1;
    if(!adopt){CloseHandle(copy);return -1;}
    return adopt(copy);
}
}  // namespace android
bool AndroDosInstallResourceDiagnostics();
bool AndroDosRegisterStrictJar(JNIEnv*);
bool AndroDosRegisterAbsentFeatures(JNIEnv*);
bool AndroDosRegisterRenderScript(JNIEnv*);
bool AndroDosRegisterInputTransferToken(JNIEnv*);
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
JavaVM* AndroDosResourceJavaVm(){return resource_vm.load(std::memory_order_acquire);}
#if defined(ANDRODOS_SQLITE)
bool AndroDosRegisterSqlite(JNIEnv*);
#endif
#if defined(ANDRODOS_MEDIA)
bool AndroDosRegisterAudio(JNIEnv*);
bool AndroDosRegisterCamera(JNIEnv*);
bool AndroDosRegisterCameraHost(JNIEnv*);
bool AndroDosRegisterCameraMetadata(JNIEnv*);
bool AndroDosRegisterImageReader(JNIEnv*);
#endif
#if defined(ANDRODOS_APP_GL)
bool AndroDosRegisterAppGl(JNIEnv*);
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
    // Old apps' JAR (v1) signatures (strict_jar.cpp).
    if(!AndroDosRegisterStrictJar(env))return 1;
    // Device features that are not here answer so (absent_features.cpp); android.renderscript (renderscript.cpp); SurfaceControlViewHost's token.
    if(!AndroDosRegisterAbsentFeatures(env) || !AndroDosRegisterRenderScript(env) || !AndroDosRegisterInputTransferToken(env))return 1;
#if defined(ANDRODOS_SQLITE)
    // A3: original SQLite JNI (sqlite_runtime.cpp).
    if(!AndroDosRegisterSqlite(env))return 1;
#endif
#if defined(ANDRODOS_MEDIA)
    // Media host: the original AudioTrack JNI over the host audio server (audio_runtime.cpp).
    if(!AndroDosRegisterAudio(env))return 1;
    // The PC's camera (CAMERA-HOST.md): android.hardware.Camera, the engine's pictures, camera2's metadata and ImageReader.
    if(!AndroDosRegisterCamera(env) || !AndroDosRegisterCameraHost(env) || !AndroDosRegisterCameraMetadata(env) || !AndroDosRegisterImageReader(env))return 1;
#endif
#if defined(ANDRODOS_APP_GL)
    // EGL and OpenGL ES for apps: the original GL JNI over the app GL layer (app_gl.cpp).
    if(!AndroDosRegisterAppGl(env))return 1;
#endif
    return 0;
}
extern "C" __declspec(dllexport) void AndroDosClearFrameworkResourceVm() {
    resource_vm.store(nullptr,std::memory_order_release);
}
