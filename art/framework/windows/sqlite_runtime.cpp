// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows) support for the original SQLite JNI
// (frameworks/base core/jni android_database_*.cpp, libs/androidfw
// CursorWindow.cpp, external/sqlite): the native Parcel bridge, ashmem (not
// available: SQLiteStatement blob descriptors fail with an IOException, as on
// a device whose ashmem fails) and registration.
#include <windows.h>
#include <jni.h>
#include <cerrno>
#include <cstdio>
#include <binder/Parcel.h>
#include "android_os_Parcel.h"

namespace {
using WriteInplace=void* (*)(jlong,size_t,int32_t*);
using ReadInplace=const void* (*)(jlong,size_t);
WriteInplace write_inplace=nullptr;
ReadInplace read_inplace=nullptr;
// The engine's Parcel lives in the ART VM module that loaded this provider.
bool resolve() {
    if(write_inplace && read_inplace)return true;
    HMODULE vm=GetModuleHandleW(L"AndroDosArtVm.dll");if(!vm)return false;
    write_inplace=reinterpret_cast<WriteInplace>(GetProcAddress(vm,"AndroDosParcelWriteInplace"));
    read_inplace=reinterpret_cast<ReadInplace>(GetProcAddress(vm,"AndroDosParcelReadInplace"));
    return write_inplace && read_inplace;
}
jfieldID native_ptr=nullptr;
}

namespace android {
void* Parcel::writeInplace(size_t length) {
    if(!resolve() || !mNative)return nullptr;
    int32_t status=OK;return write_inplace(static_cast<jlong>(mNative),length,&status);
}
status_t Parcel::read(void* out,size_t length) const {
    if(!resolve() || !mNative)return NO_INIT;
    const void* at=read_inplace(static_cast<jlong>(mNative),length);if(!at)return NOT_ENOUGH_DATA;
    std::memcpy(out,at,length);return OK;
}
status_t Parcel::readString8(String8* value) const {
    int32_t length=0;status_t status=readInt32(&length);if(status!=OK)return status;
    if(length<0)return UNEXPECTED_NULL;
    if(!resolve())return NO_INIT;
    const auto* at=static_cast<const char*>(read_inplace(static_cast<jlong>(mNative),static_cast<size_t>(length)+1));
    if(!at || at[length]!=0)return BAD_VALUE;
    value->setTo(at,static_cast<size_t>(length));return OK;
}
Parcel* parcelForJavaObject(JNIEnv* env,jobject obj) {
    if(!obj)return nullptr;
    if(!native_ptr) {
        jclass type=env->FindClass("android/os/Parcel");if(!type)return nullptr;
        native_ptr=env->GetFieldID(type,"mNativePtr","J");env->DeleteLocalRef(type);
        if(!native_ptr)return nullptr;
    }
    thread_local Parcel parcel(0);
    parcel=Parcel(env->GetLongField(obj,native_ptr));
    return &parcel;
}
}  // namespace android

// libcutils ashmem: not available on Windows.
extern "C" int ashmem_create_region(const char*,size_t){errno=ENOSYS;return -1;}
extern "C" int ashmem_set_prot_region(int,int){errno=ENOSYS;return -1;}

namespace android {
int register_android_database_CursorWindow(JNIEnv*);
int register_android_database_SQLiteConnection(JNIEnv*);
int register_android_database_SQLiteGlobal(JNIEnv*);
int register_android_database_SQLiteDebug(JNIEnv*);
int register_android_database_SQLiteRawStatement(JNIEnv*);
}
bool AndroDosRegisterSqlite(JNIEnv* env) {
    return android::register_android_database_CursorWindow(env)>=0 && !env->ExceptionCheck()
        && android::register_android_database_SQLiteConnection(env)>=0 && !env->ExceptionCheck()
        && android::register_android_database_SQLiteGlobal(env)>=0 && !env->ExceptionCheck()
        && android::register_android_database_SQLiteDebug(env)>=0 && !env->ExceptionCheck()
        && android::register_android_database_SQLiteRawStatement(env)>=0 && !env->ExceptionCheck();
}

// core/jni android_util_Log.cpp: whether Log.isLoggable(tag, VERBOSE) holds.
// The engine sets no log.tag.* properties, so it is off, as on a device by
// default.
namespace android {
bool android_util_Log_isVerboseLogEnabled(const char*) {
    return false;
}
}
