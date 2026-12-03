// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Read-only regular-file handles owned by the hosted libcore service. Guest
// descriptor integers never name CRT descriptors or raw Windows handles.
#include "windows_path.hpp"
#include <nativehelper/jni_macros.h>
#include <nativehelper/ScopedPrimitiveArray.h>
#include "ScopedBytes.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <mutex>
#include <unordered_map>
jobject AndroDosStatFileHandle(JNIEnv*,HANDLE);
namespace {
#define ADR_OS_CONSTANT(name,value) constexpr jint k##name=value;
#include "os-constants.inc"
#undef ADR_OS_CONSTANT
struct Entry {
    HANDLE handle=INVALID_HANDLE_VALUE;
    std::mutex position;
    std::atomic<bool> closing{false};
    std::atomic<jlong> owner{0};
    ~Entry(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}
};
std::mutex table_lock;
std::unordered_map<jint,std::shared_ptr<Entry>> table;
uint64_t next_descriptor=64;
constexpr size_t maximum_files=256;
jfieldID descriptor_field(JNIEnv* env,jobject fd) {
    if(!fd){jniThrowNullPointerException(env,"file descriptor");return nullptr;}
    auto type=env->FindClass("java/io/FileDescriptor");if(!type)return nullptr;
    if(!env->IsInstanceOf(fd,type)){env->DeleteLocalRef(type);jniThrowException(env,"java/lang/IllegalArgumentException","Invalid descriptor object");return nullptr;}
    auto field=env->GetFieldID(type,"descriptor","I");env->DeleteLocalRef(type);return field;
}
std::shared_ptr<Entry> lookup(JNIEnv* env,jobject fd,const char* operation) {
    auto field=descriptor_field(env,fd);if(!field)return {};
    const auto id=env->GetIntField(fd,field);std::shared_ptr<Entry> result;
    {std::lock_guard<std::mutex> guard(table_lock);auto found=table.find(id);if(found!=table.end())result=found->second;}
    if(!result || result->closing.load(std::memory_order_acquire)){adr_java::errno_exception(env,operation,kEBADF);return {};}
    return result;
}
[[noreturn]] void ownership_error() {
    std::fputs("Owned Java file descriptor ownership mismatch\n",stderr);std::fflush(stderr);std::abort();
}
void Linux_android_fdsan_exchange_owner_tag(JNIEnv* env,jobject,jobject fd,jlong expected,jlong replacement) {
    auto entry=lookup(env,fd,"exchange file owner");if(!entry)return;
    if(!entry->owner.compare_exchange_strong(expected,replacement))ownership_error();
}
jlong Linux_android_fdsan_get_owner_tag(JNIEnv* env,jobject,jobject fd) {
    auto entry=lookup(env,fd,"get file owner");return entry?entry->owner.load():0;
}
void io_error(JNIEnv* env,const char* operation,DWORD code) {
    if(code==ERROR_OPERATION_ABORTED)jniThrowException(env,"java/io/InterruptedIOException","Owned file operation interrupted by close");
    else adr_java::errno_exception(env,operation,adr_java::error(code));
}
jstring Linux_strerror(JNIEnv* env,jobject,jint number) {
    const char* message="Unmapped hosted Windows error number";
    switch(number) {
        case kENOENT:message="No such file or directory";break;
        case kEACCES:message="Windows access denied";break;
        case kEBADF:message="Invalid or closed owned file descriptor";break;
        case kEISDIR:message="Is a directory";break;
        case kENOTSUP:message="Operation unsupported by the Windows host profile";break;
        case kEMFILE:message="Owned file descriptor quota exhausted";break;
        case kEINVAL:message="Invalid argument";break;
        case kEIO:message="Windows file I/O error";break;
        case kELOOP:message="Reparse point rejected by no-follow open";break;
    }
    return env->NewStringUTF(message);
}
jobject Linux_open(JNIEnv* env,jobject,jstring name,jint flags,jint) {
    if(flags&~(kO_CLOEXEC|kO_NOFOLLOW)){adr_java::errno_exception(env,"open read-only profile",kENOTSUP);return nullptr;}
    std::wstring path;if(!adr_java::path(env,name,path))return nullptr;
    const auto path_error=adr_java::absolute_path(path);
    if(path_error){io_error(env,"open path",path_error);return nullptr;}
    if(path.size()<3 || !iswalpha(path[0]) || path[1]!=L':' || path[2]!=L'\\') {
        adr_java::errno_exception(env,"open disk namespace",kENOTSUP);return nullptr;
    }
    // Use the resolved drive path, bypassing DOS device-name aliases such as
    // NUL/COM1. Callers never supply a raw Win32 device or extended namespace.
    path=L"\\\\?\\"+path;
    auto entry=std::make_shared<Entry>();
    entry->handle=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS|((flags&kO_NOFOLLOW)?FILE_FLAG_OPEN_REPARSE_POINT:0),nullptr);
    if(entry->handle==INVALID_HANDLE_VALUE){io_error(env,"open",GetLastError());return nullptr;}
    if(GetFileType(entry->handle)!=FILE_TYPE_DISK){adr_java::errno_exception(env,"open regular file",kENOTSUP);return nullptr;}
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(entry->handle,&info)){io_error(env,"open metadata",GetLastError());return nullptr;}
    if((flags&kO_NOFOLLOW) && (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)){adr_java::errno_exception(env,"open nofollow",kELOOP);return nullptr;}
    if(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY){adr_java::errno_exception(env,"open directory",kEISDIR);return nullptr;}
    auto type=env->FindClass("java/io/FileDescriptor");if(!type)return nullptr;
    auto constructor=env->GetMethodID(type,"<init>","()V");if(!constructor)return nullptr;
    auto result=env->NewObjectA(type,constructor,nullptr);env->DeleteLocalRef(type);if(!result)return nullptr;
    auto field=descriptor_field(env,result);if(!field)return nullptr;
    jint id=0;
    {std::lock_guard<std::mutex> guard(table_lock);
        if(table.size()<maximum_files && next_descriptor<=static_cast<uint64_t>(std::numeric_limits<jint>::max())) {
            id=static_cast<jint>(next_descriptor++);table.emplace(id,entry);
        }
    }
    if(!id){env->DeleteLocalRef(result);adr_java::errno_exception(env,"owned file quota",kEMFILE);return nullptr;}
    env->SetIntField(result,field,id);return result;
}
jobject Linux_fstat(JNIEnv* env,jobject,jobject fd) {
    auto entry=lookup(env,fd,"fstat");return entry?AndroDosStatFileHandle(env,entry->handle):nullptr;
}
jlong Linux_lseek(JNIEnv* env,jobject,jobject fd,jlong offset,jint whence) {
    if(whence!=kSEEK_SET && whence!=kSEEK_CUR && whence!=kSEEK_END){adr_java::errno_exception(env,"lseek",kEINVAL);return -1;}
    auto entry=lookup(env,fd,"lseek");if(!entry)return -1;
    std::lock_guard<std::mutex> guard(entry->position);
    if(entry->closing.load(std::memory_order_acquire)){adr_java::errno_exception(env,"lseek",kEBADF);return -1;}
    LARGE_INTEGER move{},result{};move.QuadPart=offset;
    if(!SetFilePointerEx(entry->handle,move,&result,static_cast<DWORD>(whence))){io_error(env,"lseek",GetLastError());return -1;}
    return result.QuadPart;
}
jint read_file(JNIEnv* env,jobject fd,jobject data,jint offset,jint count,bool positioned,jlong position) {
    if(!data){jniThrowNullPointerException(env,"read buffer");return -1;}
    if(positioned && position<0){adr_java::errno_exception(env,"pread",kEINVAL);return -1;}
    auto bytes_class=env->FindClass("[B");if(!bytes_class)return -1;
    jlong capacity=-1;
    if(env->IsInstanceOf(data,bytes_class))capacity=env->GetArrayLength(static_cast<jarray>(data));
    else {
        auto buffer_class=env->FindClass("java/nio/ByteBuffer");if(!buffer_class)return -1;
        if(env->IsInstanceOf(data,buffer_class))capacity=env->GetDirectBufferCapacity(data);
        env->DeleteLocalRef(buffer_class);
    }
    env->DeleteLocalRef(bytes_class);if(env->ExceptionCheck())return -1;
    if(capacity<0 || offset<0 || count<0 || static_cast<jlong>(offset)+count>capacity) {
        jniThrowException(env,"java/lang/ArrayIndexOutOfBoundsException","Invalid owned read buffer range");return -1;
    }
    auto entry=lookup(env,fd,positioned?"pread":"read");if(!entry)return -1;
    if(count==0)return 0;
    ScopedBytesRW bytes(env,data);if(!bytes.get())return -1;
    std::lock_guard<std::mutex> guard(entry->position);
    if(entry->closing.load(std::memory_order_acquire)){adr_java::errno_exception(env,"read",kEBADF);return -1;}
    LARGE_INTEGER zero{},saved{},target{};target.QuadPart=position;
    if(positioned && (!SetFilePointerEx(entry->handle,zero,&saved,FILE_CURRENT) || !SetFilePointerEx(entry->handle,target,nullptr,FILE_BEGIN))) {
        io_error(env,"pread position",GetLastError());return -1;
    }
    DWORD received=0;const bool okay=ReadFile(entry->handle,bytes.get()+offset,static_cast<DWORD>(std::min(count,1024*1024)),&received,nullptr)!=FALSE;
    const auto error=okay?ERROR_SUCCESS:GetLastError();
    if(positioned && !SetFilePointerEx(entry->handle,saved,nullptr,FILE_BEGIN)){io_error(env,"pread restore position",GetLastError());return -1;}
    if(!okay && error!=ERROR_HANDLE_EOF){io_error(env,positioned?"pread":"read",error);return -1;}
    return static_cast<jint>(received);
}
jint Linux_readBytes(JNIEnv* env,jobject,jobject fd,jobject data,jint offset,jint count){return read_file(env,fd,data,offset,count,false,0);}
jint Linux_preadBytes(JNIEnv* env,jobject,jobject fd,jobject data,jint offset,jint count,jlong position){return read_file(env,fd,data,offset,count,true,position);}
void signal_close(JNIEnv* env,jclass,jobject fd) {
    auto field=descriptor_field(env,fd);if(!field)return;
    const auto id=env->GetIntField(fd,field);std::shared_ptr<Entry> entry;
    {std::lock_guard<std::mutex> guard(table_lock);auto found=table.find(id);if(found!=table.end())entry=found->second;}
    if(entry){entry->closing.store(true,std::memory_order_release);CancelIoEx(entry->handle,nullptr);}
}
void Linux_close(JNIEnv* env,jobject,jobject fd) {
    auto field=descriptor_field(env,fd);if(!field)return;
    auto type=env->GetObjectClass(fd);if(!type)return;
    auto owner_field=env->GetFieldID(type,"ownerId","J");env->DeleteLocalRef(type);if(!owner_field)return;
    const auto owner=env->GetLongField(fd,owner_field);if(env->ExceptionCheck())return;
    const auto id=env->GetIntField(fd,field);std::shared_ptr<Entry> entry;
    {std::lock_guard<std::mutex> guard(table_lock);auto found=table.find(id);if(found!=table.end()){entry=found->second;if(entry->owner.load()!=owner)ownership_error();table.erase(found);}}
    if(!entry){adr_java::errno_exception(env,"close",kEBADF);return;}
    env->SetIntField(fd,field,-1);entry->closing.store(true,std::memory_order_release);CancelIoEx(entry->handle,nullptr);
    // In-flight operations retain a shared reference; CloseHandle runs only
    // after the final operation returns. Descriptor IDs are never recycled.
}
JNINativeMethod methods[]={
    NATIVE_METHOD(Linux,strerror,"(I)Ljava/lang/String;"),
    NATIVE_METHOD(Linux,android_fdsan_exchange_owner_tag,"(Ljava/io/FileDescriptor;JJ)V"),
    NATIVE_METHOD(Linux,android_fdsan_get_owner_tag,"(Ljava/io/FileDescriptor;)J"),
    NATIVE_METHOD(Linux,open,"(Ljava/lang/String;II)Ljava/io/FileDescriptor;"),
    NATIVE_METHOD(Linux,fstat,"(Ljava/io/FileDescriptor;)Landroid/system/StructStat;"),
    NATIVE_METHOD(Linux,lseek,"(Ljava/io/FileDescriptor;JI)J"),
    NATIVE_METHOD(Linux,readBytes,"(Ljava/io/FileDescriptor;Ljava/lang/Object;II)I"),
    NATIVE_METHOD(Linux,preadBytes,"(Ljava/io/FileDescriptor;Ljava/lang/Object;IIJ)I"),
    NATIVE_METHOD(Linux,close,"(Ljava/io/FileDescriptor;)V")
};
}
void AndroDosRegisterOwnedFiles(JNIEnv* env) {
    jniRegisterNativeMethods(env,"libcore/io/Linux",methods,NELEM(methods));
    JNINativeMethod monitor[]={MAKE_JNI_NATIVE_METHOD("signalBlockedThreads","(Ljava/io/FileDescriptor;)V",signal_close)};
    jniRegisterNativeMethods(env,"libcore/io/AsynchronousCloseMonitor",monitor,NELEM(monitor));
}
