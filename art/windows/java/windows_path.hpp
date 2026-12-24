#pragma once
#include <windows.h>
#include <jni.h>
#include <nativehelper/JNIHelp.h>
#include <string>
#include <vector>
#include <cerrno>
#include <cwctype>
#include "guest_system_mount.hpp"
namespace adr_java {
inline bool path(JNIEnv* env,jstring value,std::wstring& result) {
    if(!value){jniThrowNullPointerException(env,"path");return false;}
    auto chars=env->GetStringChars(value,nullptr);if(!chars)return false;
    result.assign(reinterpret_cast<const wchar_t*>(chars),env->GetStringLength(value));
    env->ReleaseStringChars(value,chars);
    // ':' is the guest path model's to decide (guest_system_path.hpp): inside a
    // component it is stored as a stand-in, as '?' and '|' are; drive-like components are refused.
    if(result.find(L'\0')!=std::wstring::npos ||
       result.rfind(L"//",0)==0 || result.rfind(L"\\\\",0)==0) {
        jniThrowException(env,"java/lang/IllegalArgumentException","Unsupported Windows path namespace");return false;
    }
    // The app's names are guest names: absolute, or relative to its working
    // directory "/" (user.dir). They resolve in the guest file system (the
    // mounts over the runtime directory) and never name another host
    // directory, whatever the spelling (8.3 short names, "..").
    if(result.empty())return true;
    const auto mount_error=adr_system_mount::guest(result);
    if(mount_error==ERROR_INVALID_NAME){jniThrowException(env,"java/lang/IllegalArgumentException","Ambiguous guest system path");return false;}
    if(mount_error){jniThrowException(env,"java/io/IOException","Cannot resolve the guest system mount");return false;}
    return true;
}
inline DWORD absolute_path(std::wstring& result) {
    if(result.empty())return ERROR_FILE_NOT_FOUND;
    DWORD count=GetFullPathNameW(result.c_str(),0,nullptr,nullptr);
    if(!count)return GetLastError();
    std::vector<wchar_t> absolute(count);
    auto written=GetFullPathNameW(result.c_str(),count,absolute.data(),nullptr);
    if(!written || written>=count)return written?ERROR_FILENAME_EXCED_RANGE:GetLastError();
    result.assign(absolute.data(),written);
    return ERROR_SUCCESS;
}
inline int error(DWORD code) {
    switch(code){case ERROR_FILE_NOT_FOUND:case ERROR_PATH_NOT_FOUND:return 2;
    case ERROR_ACCESS_DENIED:case ERROR_SHARING_VIOLATION:return 13;
    case ERROR_DIRECTORY:return 20;case ERROR_FILENAME_EXCED_RANGE:return 36;
    case ERROR_NOT_ENOUGH_MEMORY:return 12;default:return 5;}
}
inline void errno_exception(JNIEnv* env,const char* operation,int code) {
    auto type=env->FindClass("android/system/ErrnoException");if(!type)return;
    auto constructor=env->GetMethodID(type,"<init>","(Ljava/lang/String;I)V");if(!constructor)return;
    auto name=env->NewStringUTF(operation);if(!name)return;
    auto exception=static_cast<jthrowable>(env->NewObject(type,constructor,name,static_cast<jint>(code)));
    if(exception)env->Throw(exception);
    env->DeleteLocalRef(exception);env->DeleteLocalRef(name);env->DeleteLocalRef(type);
}
struct File {HANDLE handle=INVALID_HANDLE_VALUE;~File(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}};
}
