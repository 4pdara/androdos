#include <windows.h>
#include <atomic>
#include <jni.h>
#include "android_runtime/AndroidRuntime.h"

namespace {
std::atomic<JavaVM*> resource_vm{nullptr};
bool contained() {
    HANDLE token=nullptr;if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))return false;
    DWORD value=0,received=0;
    const bool okay=GetTokenInformation(token,TokenIsAppContainer,&value,sizeof(value),&received)!=FALSE;
    CloseHandle(token);return okay && value==1;
}
}
bool AndroDosResourceIsContained() { return contained(); }
namespace android {
int register_android_content_res_ApkAssets(JNIEnv*);
int register_android_content_AssetManager(JNIEnv*);
int register_android_content_StringBlock(JNIEnv*);
JNIEnv* AndroidRuntime::getJNIEnv() {
    auto vm=resource_vm.load(std::memory_order_acquire);if(!vm)return nullptr;
    JNIEnv* env=nullptr;
    return vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)==JNI_OK ? env : nullptr;
}
}
extern "C" __declspec(dllexport) int AndroDosRegisterFrameworkResources(JNIEnv* env) {
    if(!env || !contained())return 64;
    JavaVM* vm=nullptr;if(env->GetJavaVM(&vm)!=JNI_OK || !vm)return 1;
    JavaVM* expected=nullptr;
    if(!resource_vm.compare_exchange_strong(expected,vm) && expected!=vm)return 1;
    if(android::register_android_content_StringBlock(env)!=JNI_OK || env->ExceptionCheck())return 1;
    if(android::register_android_content_res_ApkAssets(env)!=JNI_OK || env->ExceptionCheck())return 1;
    if(android::register_android_content_AssetManager(env)!=JNI_OK || env->ExceptionCheck())return 1;
    return 0;
}
extern "C" __declspec(dllexport) void AndroDosClearFrameworkResourceVm() {
    resource_vm.store(nullptr,std::memory_order_release);
}
