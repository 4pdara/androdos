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
#include <sqlite3.h>
#include <string>
#include <binder/Parcel.h>
#include "guest_system_mount.hpp"
#include "android_os_Parcel.h"

namespace {
using WriteInplace=void* (*)(jlong,size_t,int32_t*);
using ReadInplace=const void* (*)(jlong,size_t);
using SetDataPosition=int (*)(jlong,size_t);
WriteInplace write_inplace=nullptr;
ReadInplace read_inplace=nullptr;
SetDataPosition set_data_position=nullptr;
// The engine's Parcel lives in the ART VM module that loaded this provider.
bool resolve() {
    if(write_inplace && read_inplace)return true;
    HMODULE vm=GetModuleHandleW(L"AndroDosArtVm.dll");if(!vm)return false;
    write_inplace=reinterpret_cast<WriteInplace>(GetProcAddress(vm,"AndroDosParcelWriteInplace"));
    read_inplace=reinterpret_cast<ReadInplace>(GetProcAddress(vm,"AndroDosParcelReadInplace"));
    set_data_position=reinterpret_cast<SetDataPosition>(GetProcAddress(vm,"AndroDosParcelSetDataPosition"));
    return write_inplace && read_inplace;
}
jfieldID native_ptr=nullptr;
}

namespace android {
void* Parcel::writeInplace(size_t length) {
    if(!resolve() || !mNative)return nullptr;
    int32_t status=OK;return write_inplace(static_cast<jlong>(mNative),length,&status);
}
void Parcel::setDataPosition(size_t position) const {
    if(resolve() && mNative && set_data_position)set_data_position(static_cast<jlong>(mNative),position);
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
    // A few at a time: MediaPlayer's invoke holds the request and the reply.
    thread_local Parcel parcels[4]={Parcel(0),Parcel(0),Parcel(0),Parcel(0)};thread_local unsigned next=0;
    Parcel& parcel=parcels[next++%4];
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
// Guest database names (art/framework/ACTIVITY-HOST.md "Guest paths"): the
// app's databases are under /data/user/0/<id>, a guest mount. SQLite makes
// every database name absolute (xFullPathname) before it opens the database,
// its journal or its WAL, so the Windows VFS gets the host name from this one
// step; any other name is unchanged and a Windows alias of a mount is refused.
namespace {
// The Windows VFS keeps its own pAppData (its I/O methods read it), so the
// original is remembered here.
sqlite3_vfs guest_vfs{};sqlite3_vfs* windows_vfs=nullptr;
int guest_full_pathname(sqlite3_vfs* vfs,const char* name,int size,char* out) {
    (void)vfs;sqlite3_vfs* original=windows_vfs;
    if(!name || (name[0]!='/' && name[0]!='\\'))return original->xFullPathname(original,name,size,out);
    const int wide_size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,name,-1,nullptr,0);
    if(wide_size<=0)return SQLITE_CANTOPEN;
    std::wstring wide(static_cast<size_t>(wide_size),L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,name,-1,wide.data(),wide_size);wide.resize(wide.size()-1);
    for(auto& c:wide)if(c==L'/')c=L'\\';
    const auto error=adr_system_mount::translate(wide);
    if(error==ERROR_INVALID_NAME)return SQLITE_CANTOPEN;
    if(error)return original->xFullPathname(original,name,size,out);
    const int bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,wide.c_str(),-1,nullptr,0,nullptr,nullptr);
    if(bytes<=0)return SQLITE_CANTOPEN;
    std::string host(static_cast<size_t>(bytes),'\0');
    WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,wide.c_str(),-1,host.data(),bytes,nullptr,nullptr);
    return original->xFullPathname(original,host.c_str(),size,out);
}
bool register_guest_vfs() {
    if(guest_vfs.zName)return true;
    sqlite3_vfs* original=sqlite3_vfs_find(nullptr);
    if(!original || !original->xFullPathname)return false;
    windows_vfs=original;guest_vfs=*original;guest_vfs.zName="androdos-guest";guest_vfs.xFullPathname=guest_full_pathname;
    return sqlite3_vfs_register(&guest_vfs,1)==SQLITE_OK;
}
}
bool AndroDosRegisterSqlite(JNIEnv* env) {
    // The guest VFS after SQLiteGlobal's registration, which configures and
    // initializes SQLite (sqlite3_config must come before sqlite3_initialize).
    return android::register_android_database_CursorWindow(env)>=0 && !env->ExceptionCheck()
        && android::register_android_database_SQLiteConnection(env)>=0 && !env->ExceptionCheck()
        && android::register_android_database_SQLiteGlobal(env)>=0 && !env->ExceptionCheck()
        && android::register_android_database_SQLiteDebug(env)>=0 && !env->ExceptionCheck()
        && android::register_android_database_SQLiteRawStatement(env)>=0 && !env->ExceptionCheck()
        && register_guest_vfs();
}

// core/jni android_util_Log.cpp: whether Log.isLoggable(tag, VERBOSE) holds.
// The engine sets no log.tag.* properties, so it is off, as on a device by
// default.
namespace android {
bool android_util_Log_isVerboseLogEnabled(const char*) {
    return false;
}
}
