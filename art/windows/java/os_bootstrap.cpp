// Initial Windows-hosted libcore services. Unregistered OS operations remain
// unavailable; this is not a Linux syscall layer or an Android UID model.
#include <winsock2.h>
#include <windows.h>
#include <winternl.h>
#include <jni.h>
#include <nativehelper/JNIHelp.h>
#include <nativehelper/jni_macros.h>
#include <cerrno>
#include <cstdio>
#include <io.h>
#include <string>
#include <vector>

namespace {
void unsupported(JNIEnv* env,const char* operation) {
    auto type=env->FindClass("android/system/ErrnoException");
    if(!type)return;
    auto constructor=env->GetMethodID(type,"<init>","(Ljava/lang/String;I)V");
    if(!constructor)return;
    auto name=env->NewStringUTF(operation);
    if(!name)return;
    auto error=static_cast<jthrowable>(env->NewObject(type,constructor,name,static_cast<jint>(ENOTSUP)));
    if(error)env->Throw(error);
    env->DeleteLocalRef(error);env->DeleteLocalRef(name);env->DeleteLocalRef(type);
}
jint Linux_nativeGetuid() {errno=ENOTSUP;return -1;}
jint Linux_nativeGettid() {return static_cast<jint>(GetCurrentThreadId());}
jobject Linux_getpwuid(JNIEnv* env,jobject,jint) {
    unsupported(env,"Windows has no POSIX passwd/UID service in this profile");return nullptr;
}
jstring Linux_getenv(JNIEnv* env,jobject,jstring name) {
    if(!name){jniThrowNullPointerException(env,"environment name");return nullptr;}
    const auto length=env->GetStringLength(name);
    const auto* data=env->GetStringChars(name,nullptr);
    if(!data)return nullptr;
    std::wstring key(reinterpret_cast<const wchar_t*>(data),length);env->ReleaseStringChars(name,data);
    if(key.empty() || key.find(L'\0')!=std::wstring::npos || key.find(L'=')!=std::wstring::npos) {
        jniThrowException(env,"java/lang/IllegalArgumentException","Invalid environment name");return nullptr;
    }
    DWORD size=GetEnvironmentVariableW(key.c_str(),nullptr,0);
    if(size==0)return GetLastError()==ERROR_ENVVAR_NOT_FOUND ? nullptr : env->NewString(nullptr,0);
    std::vector<wchar_t> value(size);
    DWORD received=GetEnvironmentVariableW(key.c_str(),value.data(),size);
    if(received>=size){jniThrowIOException(env,EAGAIN);return nullptr;}
    return env->NewString(reinterpret_cast<const jchar*>(value.data()),static_cast<jsize>(received));
}
jobject Linux_uname(JNIEnv* env,jobject) {
    using Version=LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    auto version=reinterpret_cast<Version>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlGetVersion"));
    RTL_OSVERSIONINFOW info{};info.dwOSVersionInfoSize=sizeof(info);
    wchar_t computer[256]{};DWORD size=256;
    if(!version || version(&info)!=0 || !GetComputerNameW(computer,&size)) {
        jniThrowIOException(env,EIO);return nullptr;
    }
    char release[64]{},build[64]{};
    std::snprintf(release,sizeof(release),"%lu.%lu.%lu",info.dwMajorVersion,info.dwMinorVersion,info.dwBuildNumber);
    std::snprintf(build,sizeof(build),"Windows build %lu",info.dwBuildNumber);
    auto type=env->FindClass("android/system/StructUtsname");if(!type)return nullptr;
    auto constructor=env->GetMethodID(type,"<init>","(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V");
    if(!constructor)return nullptr;
    jstring values[]={env->NewStringUTF("Windows"),env->NewString(reinterpret_cast<const jchar*>(computer),size),
        env->NewStringUTF(release),env->NewStringUTF(build),env->NewStringUTF("x86_64")};
    if(env->ExceptionCheck())return nullptr;
    auto result=env->NewObject(type,constructor,values[0],values[1],values[2],values[3],values[4]);
    for(auto value:values)env->DeleteLocalRef(value);env->DeleteLocalRef(type);return result;
}
JNINativeMethod methods[]={
    CRITICAL_NATIVE_METHOD(Linux,nativeGetuid,"()I"),
    CRITICAL_NATIVE_METHOD(Linux,nativeGettid,"()I"),
    NATIVE_METHOD(Linux,getpwuid,"(I)Landroid/system/StructPasswd;"),
    NATIVE_METHOD(Linux,getenv,"(Ljava/lang/String;)Ljava/lang/String;"),
    NATIVE_METHOD(Linux,uname,"()Landroid/system/StructUtsname;")
};
}
void register_libcore_io_Linux(JNIEnv* env) {
    jniRegisterNativeMethods(env,"libcore/io/Linux",methods,NELEM(methods));
}
