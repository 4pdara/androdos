// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Regular-file handles owned by the hosted libcore service. Guest descriptor
// integers never name CRT descriptors or raw Windows handles. Files open for
// reading anywhere the AppContainer may read; writing (A3) opens, creates,
// truncates and appends only where Windows grants the AppContainer write
// access (its own data directory): the engine adds no rights, and every
// denial is the operating system's.
#include "windows_path.hpp"
#include "guest_environment.hpp"
#include <nativehelper/jni_macros.h>
#include <nativehelper/ScopedPrimitiveArray.h>
#include "ScopedBytes.h"
#include <nativehelper/ScopedUtfChars.h>
#include <cstring>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <io.h>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <psapi.h>
#include <string>
#include <unordered_map>
#include <vector>
jobject AndroDosStatFileHandle(JNIEnv*,HANDLE);
bool AndroDosCloseSocket(jint);
bool AndroDosSocketExchangeOwner(jint,jlong,jlong,bool*);
bool AndroDosFileFcntl(jint,jint,jint*,int*);
jint AndroDosDupSocket(jint);
bool AndroDosSendSocket(jint,HANDLE*,jint*);
jint AndroDosReceiveSocket(HANDLE,HANDLE,jint);
bool AndroDosSocketOwner(jint,jlong*);
long long AndroDosSocketTransfer(jint,char*,int,bool);
long long AndroDosSocketTransferVector(jint,jlong,jint,bool);
bool AndroDosSocketPreClose(jint);
namespace {
#define ADR_OS_CONSTANT(name,value) constexpr jint k##name=value;
#include "os-constants.inc"
#undef ADR_OS_CONSTANT
struct Entry {
    HANDLE handle=INVALID_HANDLE_VALUE;
    bool readable=true,writable=false,append=false;
    bool memory=false;  // SharedMemory (an ashmem region on a device)
    std::mutex position;
    std::atomic<bool> closing{false};
    std::atomic<jlong> owner{0};
    ~Entry(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}
};
std::mutex table_lock;
std::unordered_map<jint,std::shared_ptr<Entry>> table;
uint64_t next_descriptor=32768;  // above every number of native code (kJavaFiles, bionic_runtime.cpp), which knows these files by them
constexpr size_t maximum_files=1024;
struct View {
    HANDLE section=nullptr;void* address=nullptr;uint64_t length=0,charged=0;
    bool shared_writable=false;  // a READ_WRITE mapping: its bytes are the file's
    ~View(){if(address)UnmapViewOfFile(address);if(section)CloseHandle(section);}
};
std::mutex view_lock;
std::unordered_map<void*,std::shared_ptr<View>> views;
uint64_t mapped_bytes=0;
constexpr uint64_t maximum_mapped_bytes=uint64_t{4}*1024*1024*1024;  // address space, backed by the files
constexpr size_t maximum_views=1024;
jfieldID descriptor_field(JNIEnv* env,jobject fd) {
    if(!fd){jniThrowNullPointerException(env,"file descriptor");return nullptr;}
    auto type=env->FindClass("java/io/FileDescriptor");if(!type)return nullptr;
    if(!env->IsInstanceOf(fd,type)){env->DeleteLocalRef(type);jniThrowException(env,"java/lang/IllegalArgumentException","Invalid descriptor object");return nullptr;}
    auto field=env->GetFieldID(type,"descriptor","I");env->DeleteLocalRef(type);return field;
}
std::shared_ptr<Entry> lookup(JNIEnv* env,jobject fd,const char* operation,bool channel=false) {
    auto field=descriptor_field(env,fd);if(!field)return {};
    const auto id=env->GetIntField(fd,field);std::shared_ptr<Entry> result;
    {std::lock_guard<std::mutex> guard(table_lock);auto found=table.find(id);if(found!=table.end())result=found->second;}
    if(!result || result->closing.load(std::memory_order_acquire)){
        if(channel)jniThrowException(env,"java/io/IOException","Invalid or closed owned channel descriptor");
        else adr_java::errno_exception(env,operation,kEBADF);
        return {};
    }
    return result;
}
[[noreturn]] void ownership_error() {
    std::fputs("Owned Java file descriptor ownership mismatch\n",stderr);std::fflush(stderr);std::abort();
}
// A descriptor that is not a file may be a socket (owned_sockets.cpp).
bool socket_descriptor(JNIEnv* env,jobject fd,jint& id) {
    auto field=descriptor_field(env,fd);if(!field)return false;
    id=env->GetIntField(fd,field);
    std::lock_guard<std::mutex> guard(table_lock);return table.find(id)==table.end();
}
void Linux_android_fdsan_exchange_owner_tag(JNIEnv* env,jobject,jobject fd,jlong expected,jlong replacement) {
    jint id=0;bool matched=false;
    if(socket_descriptor(env,fd,id) && AndroDosSocketExchangeOwner(id,expected,replacement,&matched)){if(!matched)ownership_error();return;}
    if(env->ExceptionCheck())return;
    auto entry=lookup(env,fd,"exchange file owner");if(!entry)return;
    if(!entry->owner.compare_exchange_strong(expected,replacement))ownership_error();
}
jlong Linux_android_fdsan_get_owner_tag(JNIEnv* env,jobject,jobject fd) {
    jint id=0;jlong owner=0;
    if(socket_descriptor(env,fd,id) && AndroDosSocketOwner(id,&owner))return owner;
    if(env->ExceptionCheck())return 0;
    auto entry=lookup(env,fd,"get file owner");return entry?entry->owner.load():0;
}
void io_error(JNIEnv* env,const char* operation,DWORD code) {
    if(code==ERROR_OPERATION_ABORTED)jniThrowException(env,"java/io/InterruptedIOException","Owned file operation interrupted by close");
    else adr_java::errno_exception(env,operation,adr_java::error(code));
}
void channel_error(JNIEnv* env,const char* operation,DWORD code) {
    char message[160]{};std::snprintf(message,sizeof(message),"Windows channel %s error %lu",operation,code);
    jniThrowException(env,code==ERROR_OPERATION_ABORTED?"java/io/InterruptedIOException":"java/io/IOException",message);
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
jobject open_text(JNIEnv* env,const std::string& text);
// The /proc files of the app process and the processor's of /sys, made by the VM module (guest_proc.cpp).
bool proc_text(const char* guest,std::string& text) {
    using Make=int (*)(const char*,void (*)(void*,const char*,size_t),void*);
    static const Make make=[]()->Make {
        HMODULE vm=GetModuleHandleW(L"AndroDosArtVm.dll");
        return vm?reinterpret_cast<Make>(reinterpret_cast<void*>(GetProcAddress(vm,"AndroDosArtVmProcText"))):nullptr;
    }();
    return make && make(guest,[](void* data,const char* bytes,size_t size){static_cast<std::string*>(data)->assign(bytes,size);},&text);
}
jobject Linux_open(JNIEnv* env,jobject,jstring name,jint flags,jint) {
    const jint access=flags&kO_ACCMODE;
    if((flags&~(kO_ACCMODE|kO_CLOEXEC|kO_NOFOLLOW|kO_CREAT|kO_EXCL|kO_TRUNC|kO_APPEND)) || (access!=kO_RDONLY && access!=kO_WRONLY && access!=kO_RDWR)) {
        adr_java::errno_exception(env,"open flags",kENOTSUP);return nullptr;
    }
    const bool writing=access!=kO_RDONLY;
    if(name && !writing) {
        ScopedUtfChars guest(env,name);if(!guest.c_str())return nullptr;
        std::string text;
        if((!std::strncmp(guest.c_str(),"/proc/",6) || !std::strncmp(guest.c_str(),"/sys/devices/system/cpu/",24)) && proc_text(guest.c_str(),text))return open_text(env,text);
    }
    if(!writing && (flags&(kO_CREAT|kO_TRUNC|kO_APPEND))){adr_java::errno_exception(env,"open read-only creation",kEINVAL);return nullptr;}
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
    DWORD rights=access==kO_RDONLY?GENERIC_READ:access==kO_WRONLY?GENERIC_WRITE:GENERIC_READ|GENERIC_WRITE;
    DWORD disposition=OPEN_EXISTING;
    if((flags&kO_CREAT) && (flags&kO_EXCL))disposition=CREATE_NEW;
    else if((flags&kO_CREAT) && (flags&kO_TRUNC))disposition=CREATE_ALWAYS;
    else if(flags&kO_CREAT)disposition=OPEN_ALWAYS;
    else if(flags&kO_TRUNC)disposition=TRUNCATE_EXISTING;
    entry->readable=access!=kO_WRONLY;entry->writable=writing;entry->append=(flags&kO_APPEND)!=0;
    entry->handle=CreateFileW(path.c_str(),rights,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,disposition,
        FILE_ATTRIBUTE_NORMAL|(writing?0:FILE_FLAG_BACKUP_SEMANTICS)|((flags&kO_NOFOLLOW)?FILE_FLAG_OPEN_REPARSE_POINT:0),nullptr);
    if(entry->handle==INVALID_HANDLE_VALUE) {
        const auto code=GetLastError();
        if(code==ERROR_FILE_EXISTS || code==ERROR_ALREADY_EXISTS)adr_java::errno_exception(env,"open",kEEXIST);
        else io_error(env,"open",code);
        return nullptr;
    }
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
// memfd_create: an anonymous file, read, written, truncated and mapped through
// its descriptor, gone when its last handle closes: a file of the
// AppContainer's own temporary directory, deleted on close and never named
// to the app (KISS Launcher creates one; matrix run 49278704350). MFD_CLOEXEC
// is the only state a descriptor here has anyway; MFD_ALLOW_SEALING asks for
// fcntl seals, which owned files do not have (EINVAL, as a kernel without
// sealing answers).
constexpr jint kMfdCloexec=0x0001,kMfdAllowSealing=0x0002;
jobject anonymous_file(JNIEnv* env,const std::string* text,jint memory=0) {
    wchar_t directory[MAX_PATH+1]{};const DWORD length=GetTempPathW(MAX_PATH+1,directory);
    if(!length || length>MAX_PATH){io_error(env,"memfd_create",GetLastError());return nullptr;}
    wchar_t path[MAX_PATH+1]{};
    if(!GetTempFileNameW(directory,L"mfd",0,path)){io_error(env,"memfd_create",GetLastError());return nullptr;}
    auto entry=std::make_shared<Entry>();entry->writable=true;
    entry->handle=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,CREATE_ALWAYS,
        FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    if(entry->handle==INVALID_HANDLE_VALUE){const auto code=GetLastError();DeleteFileW(path);io_error(env,"memfd_create",code);return nullptr;}
    if(memory>0) {
        FILE_END_OF_FILE_INFO end{};end.EndOfFile.QuadPart=memory;entry->memory=true;
        if(!SetFileInformationByHandle(entry->handle,FileEndOfFileInfo,&end,sizeof(end))){io_error(env,"SharedMemory_create",GetLastError());return nullptr;}
    }
    if(text) {
        DWORD written=0;
        if(!WriteFile(entry->handle,text->data(),static_cast<DWORD>(text->size()),&written,nullptr) || written!=text->size() ||
           SetFilePointer(entry->handle,0,nullptr,FILE_BEGIN)==INVALID_SET_FILE_POINTER){io_error(env,"open",GetLastError());return nullptr;}
        entry->writable=false;
    }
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
jobject Linux_memfd_create(JNIEnv* env,jobject,jstring name,jint flags) {
    if(!name){jniThrowNullPointerException(env,"name");return nullptr;}
    if(flags&~(kMfdCloexec|kMfdAllowSealing) || (flags&kMfdAllowSealing)){adr_java::errno_exception(env,"memfd_create",kEINVAL);return nullptr;}
    return anonymous_file(env,nullptr);
}
// android.os.SharedMemory (and MemoryFile over it): on a device an ashmem
// region; here an anonymous file of the region's size, mapped shared, so every
// mapping sees the same bytes. Only its own descriptors have a size (-1 for
// any other file); nSetProt takes writing away from mappings made later, and
// memory is never purged, so pinning changes nothing.
jobject SharedMemory_nCreate(JNIEnv* env,jclass,jstring,jint size) {
    if(size<=0){adr_java::errno_exception(env,"SharedMemory_create",kEINVAL);return nullptr;}
    return anonymous_file(env,nullptr,size);
}
jint memory_size(JNIEnv* env,jclass,jobject fd) {
    auto entry=lookup(env,fd,"SharedMemory");if(!entry){env->ExceptionClear();return -1;}
    LARGE_INTEGER size{};
    return entry->memory && GetFileSizeEx(entry->handle,&size)?static_cast<jint>(size.QuadPart):-1;
}
jint SharedMemory_nSetProt(JNIEnv* env,jclass,jobject fd,jint protection) {
    auto entry=lookup(env,fd,"SharedMemory");if(!entry || !entry->memory){env->ExceptionClear();return kEINVAL;}
    if((protection&kPROT_WRITE)!=0)return entry->writable?0:kEINVAL;  // a protection is only ever taken away
    entry->writable=false;return 0;
}
jboolean MemoryFile_native_pin(JNIEnv*,jclass,jobject,jboolean){return JNI_FALSE;}
JNINativeMethod shared_memory_methods[]={
    MAKE_JNI_NATIVE_METHOD("nCreate","(Ljava/lang/String;I)Ljava/io/FileDescriptor;",SharedMemory_nCreate),
    MAKE_JNI_NATIVE_METHOD("nGetSize","(Ljava/io/FileDescriptor;)I",memory_size),
    MAKE_JNI_NATIVE_METHOD("nSetProt","(Ljava/io/FileDescriptor;I)I",SharedMemory_nSetProt)
};
JNINativeMethod memory_file_methods[]={
    MAKE_JNI_NATIVE_METHOD("native_pin","(Ljava/io/FileDescriptor;Z)Z",MemoryFile_native_pin),
    MAKE_JNI_NATIVE_METHOD("native_get_size","(Ljava/io/FileDescriptor;)I",memory_size)
};
// A /proc file (guest_proc.cpp): its text as it is now, in an anonymous file.
jobject open_text(JNIEnv* env,const std::string& text){return anonymous_file(env,&text);}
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
// Os.read and Os.write (and so the file streams, ParcelFileDescriptor.createPipe's too) on a
// number that is not a file: a socket or the end of a pipe (owned_sockets.cpp), or EBADF.
bool stream_number(JNIEnv* env,jobject fd,jint* id) {
    auto field=descriptor_field(env,fd);if(!field)return false;
    *id=env->GetIntField(fd,field);
    std::lock_guard<std::mutex> guard(table_lock);return table.find(*id)==table.end();
}
jint stream_result(JNIEnv* env,const char* operation,long long n) {
    if(n<0){adr_java::errno_exception(env,operation,static_cast<int>(-n));return -1;}
    return static_cast<jint>(n);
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
    jint stream=-1;
    if(!positioned && stream_number(env,fd,&stream)) {
        if(count==0)return 0;
        ScopedBytesRW bytes(env,data);if(!bytes.get())return -1;
        return stream_result(env,"read",AndroDosSocketTransfer(stream,reinterpret_cast<char*>(bytes.get())+offset,count,false));
    }
    if(env->ExceptionCheck())return -1;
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
// Writes to a descriptor opened for writing (O_APPEND writes at the end).
jint write_file(JNIEnv* env,jobject fd,jobject data,jint offset,jint count,bool positioned,jlong position) {
    if(!data){jniThrowNullPointerException(env,"write buffer");return -1;}
    if(positioned && position<0){adr_java::errno_exception(env,"pwrite",kEINVAL);return -1;}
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
        jniThrowException(env,"java/lang/ArrayIndexOutOfBoundsException","Invalid owned write buffer range");return -1;
    }
    jint stream=-1;
    if(!positioned && stream_number(env,fd,&stream)) {
        if(count==0)return 0;
        ScopedBytesRO bytes(env,data);if(!bytes.get())return -1;
        return stream_result(env,"write",AndroDosSocketTransfer(stream,const_cast<char*>(reinterpret_cast<const char*>(bytes.get()))+offset,count,true));
    }
    if(env->ExceptionCheck())return -1;
    auto entry=lookup(env,fd,positioned?"pwrite":"write");if(!entry)return -1;
    if(!entry->writable){adr_java::errno_exception(env,"write",kEBADF);return -1;}
    if(count==0)return 0;
    ScopedBytesRO bytes(env,data);if(!bytes.get())return -1;
    std::lock_guard<std::mutex> guard(entry->position);
    if(entry->closing.load(std::memory_order_acquire)){adr_java::errno_exception(env,"write",kEBADF);return -1;}
    LARGE_INTEGER zero{},saved{},target{};target.QuadPart=position;
    if(positioned && (!SetFilePointerEx(entry->handle,zero,&saved,FILE_CURRENT) || !SetFilePointerEx(entry->handle,target,nullptr,FILE_BEGIN))) {
        io_error(env,"pwrite position",GetLastError());return -1;
    }
    if(!positioned && entry->append && !SetFilePointerEx(entry->handle,zero,nullptr,FILE_END)){io_error(env,"append position",GetLastError());return -1;}
    DWORD written=0;const bool okay=WriteFile(entry->handle,bytes.get()+offset,static_cast<DWORD>(std::min(count,1024*1024)),&written,nullptr)!=FALSE;
    const auto error=okay?ERROR_SUCCESS:GetLastError();
    if(positioned && !SetFilePointerEx(entry->handle,saved,nullptr,FILE_BEGIN)){io_error(env,"pwrite restore position",GetLastError());return -1;}
    if(!okay){io_error(env,positioned?"pwrite":"write",error);return -1;}
    return static_cast<jint>(written);
}
jint Linux_pwriteBytes(JNIEnv* env,jobject,jobject fd,jobject data,jint offset,jint count,jlong position){return write_file(env,fd,data,offset,count,true,position);}
void flush_file(JNIEnv* env,jobject fd,const char* operation) {
    auto entry=lookup(env,fd,operation);if(!entry)return;
    // fsync on a read-only descriptor succeeds on Linux; Windows needs write access.
    if(entry->writable && !FlushFileBuffers(entry->handle))io_error(env,operation,GetLastError());
}
void Linux_fsync(JNIEnv* env,jobject,jobject fd){flush_file(env,fd,"fsync");}
void Linux_fdatasync(JNIEnv* env,jobject,jobject fd){flush_file(env,fd,"fdatasync");}
void Linux_ftruncate(JNIEnv* env,jobject,jobject fd,jlong length) {
    if(length<0){adr_java::errno_exception(env,"ftruncate",kEINVAL);return;}
    auto entry=lookup(env,fd,"ftruncate");if(!entry)return;
    if(!entry->writable){adr_java::errno_exception(env,"ftruncate",kEINVAL);return;}
    FILE_END_OF_FILE_INFO end{};end.EndOfFile.QuadPart=length;
    if(!SetFileInformationByHandle(entry->handle,FileEndOfFileInfo,&end,sizeof(end)))io_error(env,"ftruncate",GetLastError());
}
jint Linux_preadBytes(JNIEnv* env,jobject,jobject fd,jobject data,jint offset,jint count,jlong position){return read_file(env,fd,data,offset,count,true,position);}
void signal_close(JNIEnv* env,jclass,jobject fd) {
    auto field=descriptor_field(env,fd);if(!field)return;
    const auto id=env->GetIntField(fd,field);std::shared_ptr<Entry> entry;
    {std::lock_guard<std::mutex> guard(table_lock);auto found=table.find(id);if(found!=table.end())entry=found->second;}
    if(entry){entry->closing.store(true,std::memory_order_release);CancelIoEx(entry->handle,nullptr);}
}
void closed_for_native(jint id);
void Linux_close(JNIEnv* env,jobject,jobject fd) {
    auto field=descriptor_field(env,fd);if(!field)return;
    auto type=env->GetObjectClass(fd);if(!type)return;
    auto owner_field=env->GetFieldID(type,"ownerId","J");env->DeleteLocalRef(type);if(!owner_field)return;
    const auto owner=env->GetLongField(fd,owner_field);if(env->ExceptionCheck())return;
    const auto id=env->GetIntField(fd,field);std::shared_ptr<Entry> entry;
    {std::lock_guard<std::mutex> guard(table_lock);auto found=table.find(id);if(found!=table.end()){entry=found->second;if(entry->owner.load()!=owner)ownership_error();table.erase(found);}}
    if(!entry) {
        // Not a file: a socket of owned_sockets.cpp (A7), else EBADF.
        if(AndroDosCloseSocket(id)){env->SetIntField(fd,field,-1);return;}
        adr_java::errno_exception(env,"close",kEBADF);return;
    }
    env->SetIntField(fd,field,-1);closed_for_native(id);entry->closing.store(true,std::memory_order_release);CancelIoEx(entry->handle,nullptr);
    // In-flight operations retain a shared reference; CloseHandle runs only
    // after the final operation returns. Descriptor IDs are never recycled.
}
jlong channel_init(JNIEnv*,jclass) {SYSTEM_INFO info{};GetSystemInfo(&info);return info.dwAllocationGranularity;}
jlong channel_size(JNIEnv* env,jclass,jobject fd) {
    auto entry=lookup(env,fd,"channel size",true);if(!entry)return -1;
    LARGE_INTEGER size{};if(!GetFileSizeEx(entry->handle,&size)){channel_error(env,"size",GetLastError());return -1;}
    return size.QuadPart;
}
// FileChannel.lock and its FileLockTable (sun.nio.ch, ojluni's FileKey.c and
// FileDispatcherImpl.c over fstat64 and fcntl record locks): the key of an
// owned file is its volume serial number and file index (what st_dev and
// st_ino name on Linux), and its byte-range locks are LockFileEx ranges. Locks
// of one process that overlap are refused by the Java FileLockTable before
// they reach here, as with fcntl. Room's ProcessLock (androidx.sqlite) and
// WhatsApp lock files this way.
void file_key_init(JNIEnv* env,jobject key,jobject fd) {
    auto entry=lookup(env,fd,"file key",true);if(!entry)return;
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(entry->handle,&info)){channel_error(env,"file key",GetLastError());return;}
    auto type=env->GetObjectClass(key);if(!type)return;
    auto dev=env->GetFieldID(type,"st_dev","J");auto ino=env->GetFieldID(type,"st_ino","J");env->DeleteLocalRef(type);
    if(!dev || !ino)return;
    env->SetLongField(key,dev,static_cast<jlong>(info.dwVolumeSerialNumber));
    env->SetLongField(key,ino,static_cast<jlong>((static_cast<uint64_t>(info.nFileIndexHigh)<<32)|info.nFileIndexLow));
}
constexpr jint kLockNoLock=-1;  // FileDispatcher.NO_LOCK
OVERLAPPED lock_range(jlong position,jlong size,DWORD& low,DWORD& high) {
    // Long.MAX_VALUE is "to the end and beyond" (fcntl's l_len 0): the whole range from the position.
    const uint64_t length=size==std::numeric_limits<jlong>::max()?~uint64_t(0)-static_cast<uint64_t>(position):static_cast<uint64_t>(size);
    low=static_cast<DWORD>(length);high=static_cast<DWORD>(length>>32);
    OVERLAPPED at{};at.Offset=static_cast<DWORD>(static_cast<uint64_t>(position));at.OffsetHigh=static_cast<DWORD>(static_cast<uint64_t>(position)>>32);
    return at;
}
jint channel_lock(JNIEnv* env,jclass,jobject fd,jboolean block,jlong position,jlong size,jboolean shared) {
    if(position<0 || size<0){jniThrowException(env,"java/lang/IllegalArgumentException","Negative lock range");return kLockNoLock;}
    auto entry=lookup(env,fd,"channel lock",true);if(!entry)return kLockNoLock;
    DWORD low=0,high=0;OVERLAPPED at=lock_range(position,size,low,high);
    const DWORD flags=(shared?0:LOCKFILE_EXCLUSIVE_LOCK)|(block?0:LOCKFILE_FAIL_IMMEDIATELY);
    if(LockFileEx(entry->handle,flags,0,low,high,&at))return 0;
    const DWORD code=GetLastError();
    if(!block && (code==ERROR_LOCK_VIOLATION || code==ERROR_IO_PENDING))return kLockNoLock;
    channel_error(env,"lock",code);return kLockNoLock;
}
void channel_release(JNIEnv* env,jclass,jobject fd,jlong position,jlong size) {
    if(position<0 || size<0){jniThrowException(env,"java/lang/IllegalArgumentException","Negative lock range");return;}
    auto entry=lookup(env,fd,"channel release",true);if(!entry)return;
    DWORD low=0,high=0;OVERLAPPED at=lock_range(position,size,low,high);
    if(!UnlockFileEx(entry->handle,0,low,high,&at))channel_error(env,"release",GetLastError());
}
// sun.nio.ch.IOUtil's natives that need no pipe or socket (ojluni's IOUtil.c,
// not registered on Windows): IOUtil's class initializer reads iovMax
// (WhatsApp stopped there, run 49236705704). IOV_MAX is bionic's 1024, the
// descriptor limit is this table's quota, randomBytes is unsupported (false),
// as in OpenJDK's Unix IOUtil.c.
jint ioutil_iov_max(JNIEnv*,jclass){return 1024;}
jint ioutil_fd_limit(JNIEnv*,jclass){return static_cast<jint>(maximum_files);}
jboolean ioutil_random_bytes(JNIEnv*,jclass,jbyteArray){return JNI_FALSE;}
jint ioutil_fd_val(JNIEnv* env,jclass,jobject fd) {
    auto field=descriptor_field(env,fd);return field?env->GetIntField(fd,field):-1;
}
void ioutil_set_fd_val(JNIEnv* env,jclass,jobject fd,jint value) {
    if(auto field=descriptor_field(env,fd))env->SetIntField(fd,field,value);
}
jlong channel_position(JNIEnv* env,jclass,jobject fd,jlong position,jboolean set) {
    if(set && position<0){jniThrowException(env,"java/lang/IllegalArgumentException","Negative channel position");return -1;}
    auto entry=lookup(env,fd,"channel position",true);if(!entry)return -1;
    std::lock_guard<std::mutex> guard(entry->position);
    if(entry->closing.load(std::memory_order_acquire)){
        jniThrowException(env,"java/io/IOException","Closed owned channel descriptor");return -1;
    }
    LARGE_INTEGER offset{},actual{};offset.QuadPart=set?position:0;
    if(!SetFilePointerEx(entry->handle,offset,&actual,set?FILE_BEGIN:FILE_CURRENT)){
        channel_error(env,"position",GetLastError());return -1;
    }
    return actual.QuadPart;
}
// FileChannelImpl.map0: MAP_RO, MAP_RW (the file's own bytes) and MAP_PV
// (copy on write). The caller has grown the file to the range it maps.
jlong channel_map(JNIEnv* env,jobject channel,jint protection,jlong position,jlong length) {
    constexpr jint kReadOnly=0,kReadWrite=1,kPrivate=2;
    if(protection<kReadOnly || protection>kPrivate){jniThrowException(env,"java/lang/IllegalArgumentException","Invalid file mapping mode");return -1;}
    SYSTEM_INFO info{};GetSystemInfo(&info);
    if(position<0 || length<=0 || position%info.dwAllocationGranularity!=0) {
        jniThrowException(env,"java/lang/IllegalArgumentException","Invalid file mapping alignment or range");return -1;
    }
    auto type=env->GetObjectClass(channel);if(!type)return -1;
    auto field=env->GetFieldID(type,"fd","Ljava/io/FileDescriptor;");env->DeleteLocalRef(type);if(!field)return -1;
    auto fd=env->GetObjectField(channel,field);if(!fd)return -1;
    auto entry=lookup(env,fd,"map",true);env->DeleteLocalRef(fd);if(!entry)return -1;
    LARGE_INTEGER file_size{};if(!GetFileSizeEx(entry->handle,&file_size)){channel_error(env,"map file size",GetLastError());return -1;}
    if(file_size.QuadPart<0 || position>file_size.QuadPart || length>file_size.QuadPart-position) {
        jniThrowException(env,"java/io/IOException","Mapping exceeds the owned file");return -1;
    }
    if(protection==kReadWrite && !entry->writable){jniThrowException(env,"java/io/IOException","Permission denied");return -1;}
    const DWORD pages=protection==kReadWrite?PAGE_READWRITE:protection==kPrivate?PAGE_WRITECOPY:PAGE_READONLY;
    const DWORD access=protection==kReadWrite?FILE_MAP_READ|FILE_MAP_WRITE:protection==kPrivate?FILE_MAP_COPY:FILE_MAP_READ;
    auto view=std::make_shared<View>();view->length=static_cast<uint64_t>(length);view->shared_writable=protection==kReadWrite;
    view->charged=(view->length+info.dwPageSize-1)/info.dwPageSize*info.dwPageSize;
    DWORD error=ERROR_SUCCESS;bool quota=false;
    {
        std::lock_guard<std::mutex> guard(view_lock);
        quota=views.size()>=maximum_views || view->charged>maximum_mapped_bytes-mapped_bytes;
        if(!quota) {
            view->section=CreateFileMappingW(entry->handle,nullptr,pages,0,0,nullptr);
            if(view->section) {
                const auto offset=static_cast<uint64_t>(position);
                view->address=MapViewOfFile(view->section,access,static_cast<DWORD>(offset>>32),static_cast<DWORD>(offset),static_cast<SIZE_T>(length));
                if(view->address){views.emplace(view->address,view);mapped_bytes+=view->charged;}
                else error=GetLastError();
            } else error=GetLastError();
        }
    }
    // Allocate Java exceptions only after releasing the view-table lock: a GC
    // cleaner may itself need that lock to release another mapped view.
    if(quota){jniThrowException(env,"java/lang/OutOfMemoryError","Owned mapping quota exhausted");return -1;}
    if(!view->address){channel_error(env,"map view",error);return -1;}
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(view->address));
}
// MappedByteBuffer.isLoaded0, load0 and force0 (mincore, madvise and msync in
// the original). The buffer passes a page-aligned part of its own mapping.
// The view the range lies in; Windows maps whole pages of the last one.
std::shared_ptr<View> view_of(jlong address,jlong length) {
    if(length<0)return {};
    const auto start=static_cast<uint64_t>(address),size=static_cast<uint64_t>(length);
    std::lock_guard<std::mutex> guard(view_lock);
    for(const auto& entry:views) {
        const auto base=reinterpret_cast<uint64_t>(entry.first);const auto& view=entry.second;
        if(start>=base && start-base<=view->charged && size<=view->charged-(start-base))return view;
    }
    return {};
}
// "A false result does not necessarily imply that the content is not in
// memory" (isLoaded): Windows tells it only for pages in the working set.
jboolean mapped_is_loaded(JNIEnv*,jobject,jlong address,jlong length,jlong pages) {
    if(pages<=0 || pages>1<<20 || !view_of(address,length))return JNI_FALSE;
    SYSTEM_INFO info{};GetSystemInfo(&info);
    std::vector<PSAPI_WORKING_SET_EX_INFORMATION> state(static_cast<size_t>(pages));
    for(size_t i=0;i<state.size();++i)state[i].VirtualAddress=reinterpret_cast<void*>(static_cast<uintptr_t>(address)+i*info.dwPageSize);
    if(!K32QueryWorkingSetEx(GetCurrentProcess(),state.data(),static_cast<DWORD>(state.size()*sizeof(state[0]))))return JNI_FALSE;
    for(const auto& page:state)if(!page.VirtualAttributes.Valid)return JNI_FALSE;
    return JNI_TRUE;
}
// Advice only (madvise MADV_WILLNEED): load() then reads each page itself.
void mapped_load(JNIEnv*,jobject,jlong address,jlong length) {
    if(length<=0 || !view_of(address,length))return;
    WIN32_MEMORY_RANGE_ENTRY range{reinterpret_cast<void*>(static_cast<uintptr_t>(address)),static_cast<SIZE_T>(length)};
    PrefetchVirtualMemory(GetCurrentProcess(),1,&range,0);
}
void mapped_force(JNIEnv* env,jobject,jobject fd,jlong address,jlong length) {
    const auto view=view_of(address,length);
    if(!view){jniThrowException(env,"java/io/IOException","Unowned file mapping address or length");return;}
    if(!view->shared_writable)return;
    if(!FlushViewOfFile(reinterpret_cast<void*>(static_cast<uintptr_t>(address)),static_cast<SIZE_T>(length))){channel_error(env,"flush view",GetLastError());return;}
    // The channel may be closed by now; its mapping stays valid, and Windows
    // writes the flushed pages itself.
    auto field=descriptor_field(env,fd);if(!field)return;
    const auto id=env->GetIntField(fd,field);std::shared_ptr<Entry> entry;
    {std::lock_guard<std::mutex> guard(table_lock);auto found=table.find(id);if(found!=table.end())entry=found->second;}
    if(entry && entry->writable && !FlushFileBuffers(entry->handle))channel_error(env,"flush mapped file",GetLastError());
}
jint channel_unmap(JNIEnv* env,jclass,jlong address,jlong length) {
    std::shared_ptr<View> view;DWORD error=ERROR_SUCCESS;bool admitted=false;
    {
        std::lock_guard<std::mutex> guard(view_lock);
        auto found=views.find(reinterpret_cast<void*>(static_cast<uintptr_t>(address)));
        if(found!=views.end() && length>0 && found->second->length==static_cast<uint64_t>(length)) {
            admitted=true;view=found->second;
            if(UnmapViewOfFile(view->address)) {view->address=nullptr;mapped_bytes-=view->charged;views.erase(found);}
            else error=GetLastError();
        }
    }
    if(!admitted){jniThrowException(env,"java/lang/IllegalArgumentException","Unowned file mapping address or length");return -1;}
    if(error){channel_error(env,"unmap view",error);return -1;}
    return 0;
}
// libcore.io.Linux.mmap and munmap (Os.mmap) for owned regular files: a file
// view at a page-aligned offset, read only, as the original verifier of APK
// signatures (APK Signature Scheme v2/v3, ApkSigningBlockUtils via
// MemoryMappedFileDataSource) maps each 1 MB chunk it digests
// (art/framework/SPLIT-APK.md), or shared and writable, as SharedMemory maps
// its region. Windows maps from allocation-granularity
// offsets, so the view starts at the granule holding the offset and the
// address returned is the offset's byte in it. The views share
// FileChannel.map's quota. A request outside this profile (an address hint,
// executable or privately writable, other flags, a range past the end of the
// file) fails with EINVAL, as no file mapping is made; munmap takes exactly a
// mapping this table made, with its length.
std::unordered_map<void*,std::pair<std::shared_ptr<View>,uint64_t>> linux_maps;
jlong Linux_mmap(JNIEnv* env,jobject,jlong address,jlong length,jint protection,jint flags,jobject fd,jlong offset) {
    SYSTEM_INFO info{};GetSystemInfo(&info);
    const jint shared_or_private=kMAP_SHARED|kMAP_PRIVATE;
    const bool write=(protection&kPROT_WRITE)!=0;
    if(address!=0 || length<=0 || offset<0 || (protection!=kPROT_READ && protection!=(kPROT_READ|kPROT_WRITE)) || (write && (flags&kMAP_SHARED)==0) || (flags&~(shared_or_private|kMAP_POPULATE))!=0 ||
       (flags&shared_or_private)==0 || (flags&shared_or_private)==shared_or_private || offset%info.dwPageSize!=0) {
        adr_java::errno_exception(env,"mmap",kEINVAL);return 0;
    }
    auto entry=lookup(env,fd,"mmap");if(!entry)return 0;
    if(write && !entry->writable){adr_java::errno_exception(env,"mmap",kEACCES);return 0;}
    LARGE_INTEGER file_size{};
    if(!GetFileSizeEx(entry->handle,&file_size) || offset>file_size.QuadPart || length>file_size.QuadPart-offset) {
        adr_java::errno_exception(env,"mmap",kEINVAL);return 0;
    }
    const uint64_t base=static_cast<uint64_t>(offset)/info.dwAllocationGranularity*info.dwAllocationGranularity;
    const uint64_t delta=static_cast<uint64_t>(offset)-base;
    auto view=std::make_shared<View>();view->length=static_cast<uint64_t>(length)+delta;
    view->charged=(view->length+info.dwPageSize-1)/info.dwPageSize*info.dwPageSize;
    bool quota=false;void* result=nullptr;
    {
        std::lock_guard<std::mutex> guard(view_lock);
        quota=views.size()>=maximum_views || view->charged>maximum_mapped_bytes-mapped_bytes;
        if(!quota) {
            view->section=CreateFileMappingW(entry->handle,nullptr,write?PAGE_READWRITE:PAGE_READONLY,0,0,nullptr);
            if(view->section)view->address=MapViewOfFile(view->section,write?FILE_MAP_READ|FILE_MAP_WRITE:FILE_MAP_READ,static_cast<DWORD>(base>>32),static_cast<DWORD>(base),
                                                         static_cast<SIZE_T>(view->length));
            if(view->address) {
                result=static_cast<char*>(view->address)+delta;
                views.emplace(view->address,view);linux_maps.emplace(result,std::make_pair(view,static_cast<uint64_t>(length)));
                mapped_bytes+=view->charged;
            }
        }
    }
    // Java exceptions only after the view-table lock is released (see channel_map).
    if(!result){adr_java::errno_exception(env,"mmap",kENOMEM);return 0;}
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(result));
}
void Linux_munmap(JNIEnv* env,jobject,jlong address,jlong length) {
    bool admitted=false,unmapped=false;
    {
        std::lock_guard<std::mutex> guard(view_lock);
        auto found=linux_maps.find(reinterpret_cast<void*>(static_cast<uintptr_t>(address)));
        if(found!=linux_maps.end() && length>0 && found->second.second==static_cast<uint64_t>(length)) {
            admitted=true;auto view=found->second.first;
            if(UnmapViewOfFile(view->address)) {
                unmapped=true;views.erase(view->address);view->address=nullptr;mapped_bytes-=view->charged;linux_maps.erase(found);
            }
        }
    }
    if(!admitted || !unmapped)adr_java::errno_exception(env,"munmap",kEINVAL);
}
// Original java.io.FileInputStream natives (libcore FileInputStream.c) for
// owned regular files. Android opens these streams through IoBridge, so the
// stream's FileDescriptor already names an owned-table entry. Standard streams
// and unknown IDs are rejected as closed: this profile has no pipe skipping.
std::shared_ptr<Entry> stream_entry(JNIEnv* env,jobject stream) {
    auto type=env->GetObjectClass(stream);if(!type)return {};
    auto field=env->GetFieldID(type,"fd","Ljava/io/FileDescriptor;");env->DeleteLocalRef(type);if(!field)return {};
    auto fd=env->GetObjectField(stream,field);
    if(!fd){jniThrowException(env,"java/io/IOException","Stream Closed");return {};}
    auto entry=lookup(env,fd,"stream",true);env->DeleteLocalRef(fd);return entry;
}
// Reads the current position and, when requested, the file size while the
// entry's position lock is held so concurrent reads cannot interleave.
bool stream_position(JNIEnv* env,Entry& entry,LARGE_INTEGER& position,LARGE_INTEGER* size) {
    if(entry.closing.load(std::memory_order_acquire)){jniThrowException(env,"java/io/IOException","Stream Closed");return false;}
    LARGE_INTEGER zero{};
    if(!SetFilePointerEx(entry.handle,zero,&position,FILE_CURRENT)){channel_error(env,"stream position",GetLastError());return false;}
    if(size && !GetFileSizeEx(entry.handle,size)){channel_error(env,"stream size",GetLastError());return false;}
    return true;
}
jlong FileInputStream_length0(JNIEnv* env,jobject stream) {
    auto entry=stream_entry(env,stream);if(!entry)return -1;
    std::lock_guard<std::mutex> guard(entry->position);LARGE_INTEGER position{},size{};
    return stream_position(env,*entry,position,&size)?size.QuadPart:-1;
}
jlong FileInputStream_position0(JNIEnv* env,jobject stream) {
    auto entry=stream_entry(env,stream);if(!entry)return -1;
    std::lock_guard<std::mutex> guard(entry->position);LARGE_INTEGER position{};
    return stream_position(env,*entry,position,nullptr)?position.QuadPart:-1;
}
jlong FileInputStream_skip0(JNIEnv* env,jobject stream,jlong count) {
    auto entry=stream_entry(env,stream);if(!entry)return 0;
    std::lock_guard<std::mutex> guard(entry->position);LARGE_INTEGER current{};
    if(!stream_position(env,*entry,current,nullptr))return 0;
    // Like lseek(SEEK_CUR), reject a target before the start or past the
    // signed 64-bit range instead of letting the addition wrap.
    if((count<0 && current.QuadPart<-count) || (count>0 && current.QuadPart>std::numeric_limits<jlong>::max()-count)) {
        jniThrowException(env,"java/io/IOException","Seek error: target outside the owned file range");return 0;
    }
    LARGE_INTEGER move{},result{};move.QuadPart=count;
    if(!SetFilePointerEx(entry->handle,move,&result,FILE_CURRENT)){channel_error(env,"skip",GetLastError());return 0;}
    return result.QuadPart-current.QuadPart;
}
jint FileInputStream_available0(JNIEnv* env,jobject stream) {
    auto entry=stream_entry(env,stream);if(!entry)return 0;
    std::lock_guard<std::mutex> guard(entry->position);LARGE_INTEGER position{},size{};
    if(!stream_position(env,*entry,position,&size))return 0;
    // FIONREAD semantics for a regular file: remaining bytes, 0 past EOF,
    // clamped to INT_MAX.
    const auto remaining=size.QuadPart-position.QuadPart;
    if(remaining<=0)return 0;
    return static_cast<jint>(std::min<jlong>(remaining,std::numeric_limits<jint>::max()));
}
// NativeThread defines -1 as the platform mode without POSIX thread signals.
// Like the OpenJDK Windows backend, this mapped-only channel profile uses that
// mode. Owned file close separately cancels its Windows handle's pending I/O.
jlong channel_thread(JNIEnv*,jclass){return -1;}
void channel_signal(JNIEnv* env,jclass,jlong token) {
    if(token!=-1)jniThrowException(env,"java/lang/UnsupportedOperationException","POSIX native-thread signals are unavailable on Windows");
}
// sun.nio.ch.FileDispatcherImpl's I/O natives (ojluni FileDispatcherImpl.c,
// not registered on Windows) and FileChannelImpl.position0/transferTo0:
// FileChannel reads and writes at native addresses (IOUtil's direct
// buffers), positioned or at the file's position, scatter/gather, force,
// truncate, close. WhatsApp's SoLoader reads its compressed libraries with
// FileChannel.read(buffer, position) (pread0; matrix run 49369399500). A
// socket or pipe number (SocketDispatcher and the pipe channels use the same
// natives) goes to owned_sockets.cpp. Results are IOStatus values as
// IOUtil.c's convertReturnVal gives them (EOF -1, UNAVAILABLE -2,
// INTERRUPTED -3, THROWN -5); errors are IOException, as
// JNU_ThrowIOExceptionWithLastError throws them.
constexpr jint kIosEof=-1,kIosUnavailable=-2,kIosInterrupted=-3,kIosUnsupported=-4,kIosThrown=-5;
jint descriptor_number(JNIEnv* env,jobject fd) {
    auto field=descriptor_field(env,fd);return field?env->GetIntField(fd,field):-1;
}
std::shared_ptr<Entry> owned_entry(jint id) {
    std::lock_guard<std::mutex> guard(table_lock);auto found=table.find(id);return found==table.end()?nullptr:found->second;
}
void dispatch_error(JNIEnv* env,const char* message,int code) {
    char text[160]{};std::snprintf(text,sizeof(text),"%s (errno %d)",message,code);
    jniThrowException(env,"java/io/IOException",text);
}
// One transfer on an owned file at `position` (or the file's own position when null);
// Windows' error code, ERROR_SUCCESS with `done` bytes.
DWORD file_transfer(Entry& entry,char* data,DWORD count,bool write,const jlong* position,DWORD& done) {
    done=0;
    std::lock_guard<std::mutex> guard(entry.position);
    if(entry.closing.load(std::memory_order_acquire))return ERROR_INVALID_HANDLE;
    LARGE_INTEGER zero{},saved{},target{};
    if(position) {
        target.QuadPart=*position;
        if(!SetFilePointerEx(entry.handle,zero,&saved,FILE_CURRENT) || !SetFilePointerEx(entry.handle,target,nullptr,FILE_BEGIN))return GetLastError();
    } else if(write && entry.append && !SetFilePointerEx(entry.handle,zero,nullptr,FILE_END))return GetLastError();
    const BOOL okay=write?WriteFile(entry.handle,data,count,&done,nullptr):ReadFile(entry.handle,data,count,&done,nullptr);
    const DWORD error=okay?ERROR_SUCCESS:GetLastError();
    if(position && !SetFilePointerEx(entry.handle,saved,nullptr,FILE_BEGIN) && error==ERROR_SUCCESS)return GetLastError();
    return error==ERROR_HANDLE_EOF?ERROR_SUCCESS:error;
}
jlong dispatch(JNIEnv* env,jobject fd,jlong address,jint length,bool write,bool vector,const jlong* position) {
    const jint id=descriptor_number(env,fd);if(env->ExceptionCheck())return kIosThrown;
    if(length<0 || (position && *position<0)){jniThrowException(env,"java/lang/IllegalArgumentException","Negative length or position");return kIosThrown;}
    auto entry=owned_entry(id);
    if(!entry) {
        long long n;
        if(position)n=-kESPIPE;  // positioned I/O on a socket or pipe
        else n=vector?AndroDosSocketTransferVector(id,address,length,write)
                     :AndroDosSocketTransfer(id,reinterpret_cast<char*>(static_cast<uintptr_t>(address)),length,write);
        if(n>0)return n;
        if(n==0)return write?0:kIosEof;
        if(n==-kEAGAIN)return kIosUnavailable;
        if(n==-kEINTR)return kIosInterrupted;
        dispatch_error(env,write?"Write failed":"Read failed",static_cast<int>(-n));return kIosThrown;
    }
    if(write && !entry->writable){dispatch_error(env,"Write failed",kEBADF);return kIosThrown;}
    struct Piece {char* base;size_t length;};
    std::vector<Piece> pieces;
    if(vector) {
        auto* v=reinterpret_cast<const Piece*>(static_cast<uintptr_t>(address));
        pieces.assign(v,v+length);
    } else pieces.push_back({reinterpret_cast<char*>(static_cast<uintptr_t>(address)),static_cast<size_t>(length)});
    jlong total=0;jlong at=position?*position:0;
    for(const auto& piece:pieces) {
        size_t offset=0;
        while(offset<piece.length) {
            const DWORD count=static_cast<DWORD>(std::min<size_t>(piece.length-offset,1u<<30));DWORD done=0;
            const jlong where=at+total;
            const DWORD error=file_transfer(*entry,piece.base+offset,count,write,position?&where:nullptr,done);
            if(error) {
                if(total)return total;
                if(error==ERROR_OPERATION_ABORTED){jniThrowException(env,"java/nio/channels/AsynchronousCloseException",nullptr);return kIosThrown;}
                dispatch_error(env,write?"Write failed":"Read failed",adr_java::error(error));return kIosThrown;
            }
            total+=done;offset+=done;
            if(done<count)return total?total:(write?0:kIosEof);  // end of file (a short read) or a short write
        }
    }
    return total?total:(write?0:kIosEof);
}
jint FileDispatcherImpl_read0(JNIEnv* env,jclass,jobject fd,jlong address,jint length){return length?static_cast<jint>(dispatch(env,fd,address,length,false,false,nullptr)):0;}
jint FileDispatcherImpl_pread0(JNIEnv* env,jclass,jobject fd,jlong address,jint length,jlong position){return length?static_cast<jint>(dispatch(env,fd,address,length,false,false,&position)):0;}
jlong FileDispatcherImpl_readv0(JNIEnv* env,jclass,jobject fd,jlong address,jint length){return dispatch(env,fd,address,length,false,true,nullptr);}
jint FileDispatcherImpl_write0(JNIEnv* env,jclass,jobject fd,jlong address,jint length){return static_cast<jint>(dispatch(env,fd,address,length,true,false,nullptr));}
jint FileDispatcherImpl_pwrite0(JNIEnv* env,jclass,jobject fd,jlong address,jint length,jlong position){return static_cast<jint>(dispatch(env,fd,address,length,true,false,&position));}
jlong FileDispatcherImpl_writev0(JNIEnv* env,jclass,jobject fd,jlong address,jint length){return dispatch(env,fd,address,length,true,true,nullptr);}
jint FileDispatcherImpl_force0(JNIEnv* env,jclass,jobject fd,jboolean) {
    auto entry=lookup(env,fd,"force",true);if(!entry)return kIosThrown;
    // fsync of a descriptor open only for reading succeeds on Linux; Windows needs write access.
    if(entry->writable && !FlushFileBuffers(entry->handle)){dispatch_error(env,"Force failed",adr_java::error(GetLastError()));return kIosThrown;}
    return 0;
}
jint FileDispatcherImpl_truncate0(JNIEnv* env,jclass,jobject fd,jlong size) {
    auto entry=lookup(env,fd,"truncate",true);if(!entry)return kIosThrown;
    if(size<0 || !entry->writable){dispatch_error(env,"Truncation failed",kEINVAL);return kIosThrown;}
    FILE_END_OF_FILE_INFO end{};end.EndOfFile.QuadPart=size;
    if(!SetFileInformationByHandle(entry->handle,FileEndOfFileInfo,&end,sizeof(end))){dispatch_error(env,"Truncation failed",adr_java::error(GetLastError()));return kIosThrown;}
    return 0;
}
// close0 closes as libcore's close does (fdsan's owner tag checked); preClose0 makes blocked
// operations return before the close (the original dup2s /dev/null over the number).
void FileDispatcherImpl_close0(JNIEnv* env,jclass,jobject fd) {
    if(descriptor_number(env,fd)==-1 || env->ExceptionCheck())return;
    Linux_close(env,nullptr,fd);
    if(env->ExceptionCheck()){env->ExceptionClear();dispatch_error(env,"Close failed",kEBADF);}
}
void FileDispatcherImpl_preClose0(JNIEnv* env,jclass,jobject fd) {
    const jint id=descriptor_number(env,fd);if(env->ExceptionCheck())return;
    if(auto entry=owned_entry(id)){entry->closing.store(true,std::memory_order_release);CancelIoEx(entry->handle,nullptr);return;}
    AndroDosSocketPreClose(id);
}
// A number of either table; false when it is neither's.
// Native code may have been given this number: what it keeps of the file goes with it (bionic_runtime.cpp).
void closed_for_native(jint id) {
    static const auto closed=[] {
        HMODULE vm=GetModuleHandleW(L"AndroDosArtVm.dll");
        return vm?reinterpret_cast<void (*)(jint)>(reinterpret_cast<void*>(GetProcAddress(vm,"AndroDosArtVmJavaFileClosed"))):nullptr;
    }();
    if(closed)closed(id);
}
bool close_number(jint id) {
    std::shared_ptr<Entry> entry;
    {std::lock_guard<std::mutex> guard(table_lock);auto found=table.find(id);if(found!=table.end()){entry=found->second;table.erase(found);}}
    if(entry){closed_for_native(id);entry->closing.store(true,std::memory_order_release);CancelIoEx(entry->handle,nullptr);return true;}
    return AndroDosCloseSocket(id);
}
void FileDispatcherImpl_closeIntFD(JNIEnv* env,jclass,jint id) {
    if(id!=-1 && !close_number(id))dispatch_error(env,"Close failed",kEBADF);
}
// FileChannelImpl.position0: the file's position (offset -1) or a new one.
jlong FileChannelImpl_position0(JNIEnv* env,jobject,jobject fd,jlong offset) {
    auto entry=lookup(env,fd,"position",true);if(!entry)return kIosThrown;
    std::lock_guard<std::mutex> guard(entry->position);
    LARGE_INTEGER move{},actual{};move.QuadPart=offset<0?0:offset;
    if(!SetFilePointerEx(entry->handle,move,&actual,offset<0?FILE_CURRENT:FILE_BEGIN)){dispatch_error(env,"Seek failed",adr_java::error(GetLastError()));return kIosThrown;}
    return actual.QuadPart;
}
// transferTo0: no sendfile here; IOS_UNSUPPORTED makes FileChannel copy through buffers, as
// on a platform without it.
jlong FileChannelImpl_transferTo0(JNIEnv*,jobject,jobject,jlong,jlong,jobject){return kIosUnsupported;}
// java.lang.UNIXProcess (ojluni UNIXProcess_md.c, not registered on
// Windows): Runtime.exec and ProcessBuilder.start. An app process here
// cannot start another process (the AppContainer's job admits one process)
// and the guest file system holds no programs to run, so forkAndExec fails
// as exec of a missing program does on Linux: IOException "error=2, No such
// file or directory" (EACCES, error=13, for a guest path that exists), which
// ProcessBuilder reports as "Cannot run program". Privacy Browser runs a
// command when a page finishes loading (matrix run 49393741511).
//
// One command every device has is answered here instead: chmod, which apps
// run on their own files and do not expect to be missing (KOReader's start
// fails on the exception, run 51788126473). It does what Os.chmod does here
// (the files must exist; modes are not kept) with toybox's messages and exit
// status. No process starts: the "process" has ended when start() returns.
std::mutex ended_lock;
std::map<jint,jint>& ended_commands(){static auto* value=new std::map<jint,jint>;return *value;}
bool guest_exists(const std::string& name) {
    const int n=MultiByteToWideChar(CP_UTF8,0,name.c_str(),-1,nullptr,0);
    std::wstring wide(static_cast<size_t>(std::max(n,1)),L'\0');
    if(n>0)MultiByteToWideChar(CP_UTF8,0,name.c_str(),-1,wide.data(),n);
    wide.resize(wcslen(wide.c_str()));
    return adr_system_mount::guest(wide)==ERROR_SUCCESS && GetFileAttributesW(wide.c_str())!=INVALID_FILE_ATTRIBUTES;
}
bool chmod_mode(const std::string& text) {
    if(text.empty())return false;
    if(text.find_first_not_of("01234567")==std::string::npos)return text.size()<=5 && std::stoi(text,nullptr,8)<=07777;
    size_t i=0;
    for(;;) {  // [ugoa]*([-+=][rwxXstugo]*)+, separated by commas
        while(i<text.size() && std::strchr("ugoa",text[i]))++i;
        if(i>=text.size() || !std::strchr("-+=",text[i]))return false;
        while(i<text.size() && std::strchr("-+=rwxXstugo",text[i]))++i;
        if(i==text.size())return true;
        if(text[i++]!=',')return false;
    }
}
jint run_chmod(const std::vector<std::string>& arguments,const std::string& directory,std::string& messages) {
    size_t i=0;
    for(;i<arguments.size() && arguments[i].size()>1 && arguments[i][0]=='-' && arguments[i].find_first_not_of("RcfvHLP",1)==std::string::npos;++i);
    if(i<arguments.size() && arguments[i]=="--")++i;
    if(arguments.size()<i+2){messages="chmod: Needs 2 arguments\n";return 1;}
    if(!chmod_mode(arguments[i])){messages="chmod: bad mode '"+arguments[i]+"'\n";return 1;}
    jint status=0;
    for(++i;i<arguments.size();++i) {
        const std::string& file=arguments[i];
        if(!file.empty() && guest_exists(file[0]=='/'?file:directory+"/"+file))continue;
        messages+="chmod: "+file+": No such file or directory\n";status=1;
    }
    return status;
}
// A pipe through android.system.Os: the end the caller keeps, after `text` was written and the
// other end was closed. -1 with an exception pending.
jint finished_pipe(JNIEnv* env,bool reads,const std::string& text) {
    auto os=env->FindClass("android/system/Os");if(!os)return -1;
    auto pipe=env->GetStaticMethodID(os,"pipe","()[Ljava/io/FileDescriptor;"),close=env->GetStaticMethodID(os,"close","(Ljava/io/FileDescriptor;)V");
    auto write=env->GetStaticMethodID(os,"write","(Ljava/io/FileDescriptor;[BII)I");if(!pipe || !close || !write)return -1;
    auto ends=static_cast<jobjectArray>(env->CallStaticObjectMethod(os,pipe));if(env->ExceptionCheck() || !ends)return -1;
    auto kept=env->GetObjectArrayElement(ends,reads?0:1),other=env->GetObjectArrayElement(ends,reads?1:0);
    if(reads && !text.empty()) {
        const auto size=static_cast<jsize>(text.size());auto bytes=env->NewByteArray(size);if(!bytes)return -1;
        env->SetByteArrayRegion(bytes,0,size,reinterpret_cast<const jbyte*>(text.data()));
        env->CallStaticIntMethod(os,write,other,bytes,0,size);if(env->ExceptionCheck())return -1;
    }
    env->CallStaticVoidMethod(os,close,other);if(env->ExceptionCheck())return -1;
    auto type=env->GetObjectClass(kept);auto number=env->GetMethodID(type,"getInt$","()I");
    return number?env->CallIntMethod(kept,number):-1;
}
std::string byte_text(JNIEnv* env,jbyteArray bytes) {
    std::string text(bytes?static_cast<size_t>(env->GetArrayLength(bytes)):0,'\0');
    if(!text.empty())env->GetByteArrayRegion(bytes,0,static_cast<jsize>(text.size()),reinterpret_cast<jbyte*>(text.data()));
    return text;
}
void UNIXProcess_initIDs(JNIEnv*,jclass){}
jint UNIXProcess_forkAndExec(JNIEnv* env,jobject,jbyteArray program,jbyteArray argument_block,jint argument_count,jbyteArray,jint,jbyteArray directory,jintArray streams,jboolean errors_to_output) {
    int code=kENOENT;
    if(program) {
        std::string name=byte_text(env,program);while(!name.empty() && name.back()=='\0')name.pop_back();
        if((name=="chmod" || name=="/system/bin/chmod") && streams && env->GetArrayLength(streams)==3) {
            std::vector<std::string> arguments;const std::string block=byte_text(env,argument_block);
            for(size_t at=0;arguments.size()<static_cast<size_t>(std::max<jint>(argument_count,0)) && at<block.size();at+=arguments.back().size()+1)arguments.emplace_back(block.c_str()+at);
            std::string folder=byte_text(env,directory);folder.resize(std::strlen(folder.c_str()));
            if(folder.empty()) {  // ProcessBuilder without a folder: the app's own
                char own[4096]="";const auto& process=adr_guest_environment::api();
                if(process.folder)folder.assign(own,std::min(process.folder(own,sizeof own),sizeof own-1));
            }
            std::string messages;const jint status=run_chmod(arguments,folder,messages);
            // -1 asks for a pipe; another number is a descriptor the caller redirected to.
            jint wanted[3]={-1,-1,-1};env->GetIntArrayRegion(streams,0,3,wanted);
            jint made[3]={-1,-1,-1};
            for(int i=0;i<3;++i)if(wanted[i]==-1 && !(i==2 && errors_to_output)) {
                made[i]=finished_pipe(env,i!=0,i==(errors_to_output?1:2)?messages:std::string());
                if(env->ExceptionCheck())return -1;
            }
            env->SetIntArrayRegion(streams,0,3,made);
            std::fprintf(stderr,"ANDRODOS_PROCESS chmod arguments=%d status=%d (answered in the app's process)\n",static_cast<int>(arguments.size()),static_cast<int>(status));std::fflush(stderr);
            static jint next=static_cast<jint>(GetCurrentProcessId()&0x3fffff)+1;
            std::lock_guard<std::mutex> guard(ended_lock);ended_commands()[next]=status;return next++;
        }
        if(!name.empty() && name[0]=='/' && guest_exists(name))code=kEACCES;
        std::fprintf(stderr,"ANDRODOS_PROCESS exec refused program=%s error=%d (an app process starts no other process here)\n",name.c_str(),code);std::fflush(stderr);
    }
    char message[96];std::snprintf(message,sizeof(message),"error=%d, %s",code,code==kEACCES?"Permission denied":"No such file or directory");
    jniThrowException(env,"java/io/IOException",message);
    return -1;
}
jint UNIXProcess_waitForProcessExit(JNIEnv*,jobject,jint process) {
    std::lock_guard<std::mutex> guard(ended_lock);const auto found=ended_commands().find(process);
    if(found==ended_commands().end())return -1;  // no such process was started
    const jint status=found->second;ended_commands().erase(found);return status;
}
void UNIXProcess_destroyProcess(JNIEnv*,jclass,jint){}
JNINativeMethod methods[]={
    NATIVE_METHOD(Linux,strerror,"(I)Ljava/lang/String;"),
    NATIVE_METHOD(Linux,android_fdsan_exchange_owner_tag,"(Ljava/io/FileDescriptor;JJ)V"),
    NATIVE_METHOD(Linux,android_fdsan_get_owner_tag,"(Ljava/io/FileDescriptor;)J"),
    NATIVE_METHOD(Linux,open,"(Ljava/lang/String;II)Ljava/io/FileDescriptor;"),
    NATIVE_METHOD(Linux,memfd_create,"(Ljava/lang/String;I)Ljava/io/FileDescriptor;"),
    NATIVE_METHOD(Linux,fstat,"(Ljava/io/FileDescriptor;)Landroid/system/StructStat;"),
    NATIVE_METHOD(Linux,lseek,"(Ljava/io/FileDescriptor;JI)J"),
    NATIVE_METHOD(Linux,readBytes,"(Ljava/io/FileDescriptor;Ljava/lang/Object;II)I"),
    NATIVE_METHOD(Linux,preadBytes,"(Ljava/io/FileDescriptor;Ljava/lang/Object;IIJ)I"),
    NATIVE_METHOD(Linux,pwriteBytes,"(Ljava/io/FileDescriptor;Ljava/lang/Object;IIJ)I"),
    NATIVE_METHOD(Linux,fsync,"(Ljava/io/FileDescriptor;)V"),
    NATIVE_METHOD(Linux,fdatasync,"(Ljava/io/FileDescriptor;)V"),
    NATIVE_METHOD(Linux,ftruncate,"(Ljava/io/FileDescriptor;J)V"),
    NATIVE_METHOD(Linux,close,"(Ljava/io/FileDescriptor;)V"),
    NATIVE_METHOD(Linux,mmap,"(JJIILjava/io/FileDescriptor;J)J"),
    NATIVE_METHOD(Linux,munmap,"(JJ)V")
};
}
// The framework's SharedMemory and MemoryFile: framework_services.cpp, in the
// VM's module, calls this through GetProcAddress once framework.jar is there.
extern "C" bool AndroDosGuestRegisterFrameworkMemory(JNIEnv* env) {
    for(auto [name,methods,count]:{std::tuple{"android/os/SharedMemory",shared_memory_methods,sizeof(shared_memory_methods)/sizeof(shared_memory_methods[0])},
                                   std::tuple{"android/os/MemoryFile",memory_file_methods,sizeof(memory_file_methods)/sizeof(memory_file_methods[0])}}) {
        auto type=env->FindClass(name);if(!type)return false;
        const bool bound=env->RegisterNatives(type,methods,static_cast<jint>(count))==JNI_OK;env->DeleteLocalRef(type);
        if(!bound || env->ExceptionCheck())return false;
    }
    return true;
}
// A new Windows handle for the file an owned descriptor names, for native
// code that receives the descriptor from Java and reads the file itself (the
// media extractors, art/framework/MEDIA-HOST.md: NuMediaExtractor dups the
// descriptor an app passes to MediaExtractor or SoundPool). Like a POSIX dup,
// the handle shares the file position; access is the descriptor's own. Null
// (ERROR_INVALID_HANDLE) for a descriptor this table does not own or that is
// closing. The caller owns the handle.
extern "C" __attribute__((visibility("default"))) HANDLE AndroDosGuestFileHandle(jint descriptor) {
    std::shared_ptr<Entry> entry;
    {std::lock_guard<std::mutex> guard(table_lock);auto found=table.find(descriptor);if(found!=table.end())entry=found->second;}
    if(!entry || entry->closing.load(std::memory_order_acquire) || entry->handle==INVALID_HANDLE_VALUE) {
        SetLastError(ERROR_INVALID_HANDLE);return nullptr;
    }
    HANDLE copy=nullptr;
    if(!DuplicateHandle(GetCurrentProcess(),entry->handle,GetCurrentProcess(),&copy,0,FALSE,DUPLICATE_SAME_ACCESS))return nullptr;
    return copy;
}
// Whether that descriptor may write (a SharedMemory whose setProtect took writing away may not).
extern "C" __attribute__((visibility("default"))) bool AndroDosGuestFileWritable(jint descriptor) {
    std::lock_guard<std::mutex> guard(table_lock);auto found=table.find(descriptor);return found!=table.end() && found->second->writable;
}
// What that descriptor may do, for native code that is given its number: 1 read, 2 write, 4 append, 8 a SharedMemory. 0: not one of this table's.
extern "C" __attribute__((visibility("default"))) int AndroDosGuestFileAccess(jint descriptor) {
    std::lock_guard<std::mutex> guard(table_lock);auto found=table.find(descriptor);
    if(found==table.end() || found->second->closing.load(std::memory_order_acquire))return 0;
    const Entry& entry=*found->second;return (entry.readable?1:0)|(entry.writable?2:0)|(entry.append?4:0)|(entry.memory?8:0);
}
// The file an app names by its path to native code that opens it itself, for
// reading (MediaExtractor.setDataSource(String), whose path reaches
// libdatasource's FileSource): the guest's name, resolved as Linux.open does.
// JNI's UTF-8, where a character beyond U+FFFF may be two of three bytes. Null
// with GetLastError for a name or a file that open refuses. The caller owns the
// handle.
extern "C" __attribute__((visibility("default"))) HANDLE AndroDosGuestOpenForReading(const char* name) {
    const auto refuse=[](DWORD code)->HANDLE{SetLastError(code);return nullptr;};
    std::wstring path;
    for(const auto* at=reinterpret_cast<const unsigned char*>(name?name:"");*at;) {
        const int more=*at<0x80?0:(*at&0xE0)==0xC0?1:(*at&0xF0)==0xE0?2:(*at&0xF8)==0xF0?3:-1;
        if(more<0)return refuse(ERROR_INVALID_NAME);
        uint32_t c=more==0?*at:*at&(0x3Fu>>more);++at;
        for(int i=0;i<more;++i,++at){if((*at&0xC0)!=0x80)return refuse(ERROR_INVALID_NAME);c=(c<<6)|(*at&0x3Fu);}
        if(!c || c>0x10FFFF)return refuse(ERROR_INVALID_NAME);
        if(c>0xFFFF){path+=static_cast<wchar_t>(0xD800+((c-0x10000)>>10));c=0xDC00+((c-0x10000)&0x3FF);}
        path+=static_cast<wchar_t>(c);
    }
    if(path.rfind(L"//",0)==0 || path.rfind(L"\\\\",0)==0)return refuse(ERROR_INVALID_NAME);
    if(path.empty())return refuse(ERROR_FILE_NOT_FOUND);
    if(const auto code=adr_system_mount::guest(path))return refuse(code);
    if(const auto code=adr_java::absolute_path(path))return refuse(code);
    if(path.size()<3 || !iswalpha(path[0]) || path[1]!=L':' || path[2]!=L'\\')return refuse(ERROR_INVALID_NAME);
    path=L"\\\\?\\"+path;
    HANDLE handle=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(handle==INVALID_HANDLE_VALUE)return nullptr;
    if(GetFileType(handle)!=FILE_TYPE_DISK){CloseHandle(handle);return refuse(ERROR_NOT_SUPPORTED);}
    return handle;
}
// Descriptors of Parcels (framework_parcel.cpp, in the VM's module). A Parcel
// holds a number of its own for each, as libbinder dups what it is given:
// -1 for a number of neither table.
extern "C" __attribute__((visibility("default"))) jint AndroDosGuestDupDescriptor(jint descriptor) {
    jint copy=-1;int error=0;
    return AndroDosFileFcntl(descriptor,kF_DUPFD_CLOEXEC,&copy,&error)?copy:AndroDosDupSocket(descriptor);
}
// One for another process (art/framework/SYSTEM-APPS.md "Processes of their
// own"): Windows handles made for it alone, which the engine takes out of this
// process, two u32 in one number (the high one 0 for a file). They carry no more
// than the descriptor may do, whatever this process's own handle may: a
// SharedMemory made read-only is read-only there too. *kind goes along: what the
// descriptor may do (AndroDosGuestFileAccess), or 0x100 and a socket's type.
// 0: this one cannot go (a network socket).
constexpr int kSocketKind=0x100;
extern "C" __attribute__((visibility("default"))) uint64_t AndroDosGuestSendDescriptor(jint descriptor,int* kind) {
    std::shared_ptr<Entry> entry;
    {std::lock_guard<std::mutex> guard(table_lock);auto found=table.find(descriptor);if(found!=table.end())entry=found->second;}
    const auto value=[](HANDLE handle){return static_cast<uint64_t>(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(handle)));};
    if(entry) {
        HANDLE copy=nullptr;const bool all=entry->readable && entry->writable && !entry->append;
        const DWORD access=(entry->readable?FILE_GENERIC_READ:0)|(entry->append?FILE_APPEND_DATA|FILE_READ_ATTRIBUTES|SYNCHRONIZE:entry->writable?FILE_GENERIC_WRITE|FILE_READ_ATTRIBUTES:0);
        if(entry->closing.load(std::memory_order_acquire))return 0;
        if(!DuplicateHandle(GetCurrentProcess(),entry->handle,GetCurrentProcess(),&copy,all?0:access,FALSE,all?DUPLICATE_SAME_ACCESS:0))return 0;
        *kind=(entry->readable?1:0)|(entry->writable?2:0)|(entry->append?4:0)|(entry->memory?8:0);
        return value(copy);
    }
    HANDLE ends[2]{};jint type=0;
    if(!AndroDosSendSocket(descriptor,ends,&type))return 0;
    *kind=kSocketKind|type;return value(ends[0])|value(ends[1])<<32;
}
extern "C" __attribute__((visibility("default"))) void AndroDosGuestCloseSent(uint64_t handles) {
    for(const uint64_t each:{handles&0xffffffffu,handles>>32})if(each)CloseHandle(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(each)));
}
// What the engine put into this process for one that was sent: a number of its own, or -1. The handles are this function's in every case.
extern "C" __attribute__((visibility("default"))) jint AndroDosGuestReceiveDescriptor(uint64_t handles,int kind) {
    const auto handle=[](uint64_t value){return reinterpret_cast<HANDLE>(static_cast<uintptr_t>(value));};
    const uint64_t first=handles&0xffffffffu,second=handles>>32;
    if(kind&kSocketKind) {
        if(!first || !second){AndroDosGuestCloseSent(handles);return -1;}
        return AndroDosReceiveSocket(handle(first),handle(second),kind&~kSocketKind);
    }
    if(!first || second || !(kind&3)){AndroDosGuestCloseSent(handles);return -1;}
    // The position is the sender's as well, as of a descriptor Binder passes on: it stays where it is.
    auto entry=std::make_shared<Entry>();entry->handle=handle(first);
    entry->readable=(kind&1)!=0;entry->writable=(kind&2)!=0;entry->append=(kind&4)!=0;entry->memory=(kind&8)!=0;
    std::lock_guard<std::mutex> guard(table_lock);
    if(table.size()>=maximum_files || next_descriptor>static_cast<uint64_t>(std::numeric_limits<jint>::max()))return -1;
    const jint id=static_cast<jint>(next_descriptor++);table.emplace(id,std::move(entry));return id;
}
// Closes a descriptor of the app that Java detached for native code (PdfRenderer's
// document, art/framework/PDF-HOST.md). False for a number of neither table.
extern "C" __attribute__((visibility("default"))) bool AndroDosGuestCloseFile(jint descriptor){return close_number(descriptor);}
// The reverse, for the resource JNI's asset file descriptors
// (AssetManager.openFd and openNonAssetFd, Resources.openRawResourceFd;
// art/framework/windows-resource-jni.patch): the APK file the asset is stored
// in, uncompressed, opened by androidfw, becomes a read-only descriptor of this
// table, so the app reads it (FileInputStream, FileChannel.map) as on a device.
// So does a file the Windows user chose to save to (framework_desktop.cpp),
// writable as the engine opened it.
// The table takes the handle in every case (closed on failure). -1 for a
// handle that is not a regular disk file, or when the quota is reached.
extern "C" __attribute__((visibility("default"))) jint AndroDosGuestAdoptFile(HANDLE handle,jint writable,jint append) {
    if(!handle || handle==INVALID_HANDLE_VALUE)return -1;
    auto entry=std::make_shared<Entry>();entry->handle=handle;entry->writable=writable!=0;entry->append=append!=0;
    BY_HANDLE_FILE_INFORMATION info{};
    if(GetFileType(handle)!=FILE_TYPE_DISK || !GetFileInformationByHandle(handle,&info) || (info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))return -1;
    LARGE_INTEGER start{};
    if(!SetFilePointerEx(handle,start,nullptr,FILE_BEGIN))return -1;
    std::lock_guard<std::mutex> guard(table_lock);
    if(table.size()>=maximum_files || next_descriptor>static_cast<uint64_t>(std::numeric_limits<jint>::max()))return -1;
    const jint id=static_cast<jint>(next_descriptor++);table.emplace(id,entry);return id;
}
extern "C" __attribute__((visibility("default"))) jint AndroDosGuestAdoptReadOnlyFile(HANDLE handle){return AndroDosGuestAdoptFile(handle,0,0);}
// fcntl on a file's number, for libcore.io.Linux (owned_sockets.cpp asks here
// first): false for a number that is not a file of this table. F_DUPFD gives a
// new number of the same open file, as a POSIX dup does (one position, the
// descriptor's own access, no fdsan owner): ParcelFileDescriptor.dup and
// Os.dup. No number is inherited and files never block, so the descriptor
// flags and O_NONBLOCK are accepted. *error is a Linux errno, or 0.
bool AndroDosFileFcntl(jint id,jint command,jint* result,int* error) {
    std::shared_ptr<Entry> entry;
    {std::lock_guard<std::mutex> guard(table_lock);auto found=table.find(id);if(found!=table.end())entry=found->second;}
    if(!entry)return false;
    *result=-1;*error=0;
    if(entry->closing.load(std::memory_order_acquire)){*error=kEBADF;return true;}
    switch(command) {
    case kF_GETFD:*result=kFD_CLOEXEC;return true;
    case kF_GETFL:*result=(!entry->readable?kO_WRONLY:entry->writable?kO_RDWR:kO_RDONLY)|(entry->append?kO_APPEND:0);return true;
    case kF_SETFD:case kF_SETFL:*result=0;return true;
    case kF_DUPFD:case kF_DUPFD_CLOEXEC:break;
    default:*error=kEINVAL;return true;
    }
    auto copy=std::make_shared<Entry>();copy->readable=entry->readable;copy->writable=entry->writable;copy->append=entry->append;copy->memory=entry->memory;
    if(!DuplicateHandle(GetCurrentProcess(),entry->handle,GetCurrentProcess(),&copy->handle,0,FALSE,DUPLICATE_SAME_ACCESS)) {
        copy->handle=INVALID_HANDLE_VALUE;*error=adr_java::error(GetLastError());return true;
    }
    std::lock_guard<std::mutex> guard(table_lock);
    if(table.size()>=maximum_files || next_descriptor>static_cast<uint64_t>(std::numeric_limits<jint>::max())){*error=kEMFILE;return true;}
    *result=static_cast<jint>(next_descriptor++);table.emplace(*result,std::move(copy));return true;
}
// A descriptor a LocalSocket carried that nobody received (owned_sockets.cpp).
void AndroDosCloseDescriptor(jint id){close_number(id);}
// Writes and syncs on owned descriptors for the standard-stream and
// FileDescriptor natives registered elsewhere.
jint AndroDosOwnedWriteBytes(JNIEnv* env,jobject fd,jobject data,jint offset,jint count){return write_file(env,fd,data,offset,count,false,0);}
// FileDescriptor.sync: standard streams through the CRT, owned files by
// flushing their Windows handle.
void FileDescriptor_sync(JNIEnv* env,jobject fd) {
    auto field=descriptor_field(env,fd);if(!field)return;
    const int descriptor=env->GetIntField(fd,field);
    if(descriptor>=0 && descriptor<=2) {
        if(_get_osfhandle(descriptor)==-1 || _commit(descriptor)!=0)jniThrowException(env,"java/io/SyncFailedException","Windows CRT commit failed");
        return;
    }
    flush_file(env,fd,"sync");
    if(env->ExceptionCheck()){env->ExceptionClear();jniThrowException(env,"java/io/SyncFailedException","Owned file sync failed");}
}
void AndroDosRegisterOwnedFiles(JNIEnv* env) {
    jniRegisterNativeMethods(env,"libcore/io/Linux",methods,NELEM(methods));
    JNINativeMethod monitor[]={MAKE_JNI_NATIVE_METHOD("signalBlockedThreads","(Ljava/io/FileDescriptor;)V",signal_close)};
    jniRegisterNativeMethods(env,"libcore/io/AsynchronousCloseMonitor",monitor,NELEM(monitor));
    JNINativeMethod channels[]={
        MAKE_JNI_NATIVE_METHOD("initIDs","()J",channel_init),
        MAKE_JNI_NATIVE_METHOD("map0","(IJJ)J",channel_map),
        MAKE_JNI_NATIVE_METHOD("unmap0","(JJ)I",channel_unmap),
        MAKE_JNI_NATIVE_METHOD("position0","(Ljava/io/FileDescriptor;J)J",FileChannelImpl_position0),
        MAKE_JNI_NATIVE_METHOD("transferTo0","(Ljava/io/FileDescriptor;JJLjava/io/FileDescriptor;)J",FileChannelImpl_transferTo0)
    };
    jniRegisterNativeMethods(env,"sun/nio/ch/FileChannelImpl",channels,NELEM(channels));
    JNINativeMethod mapped[]={
        MAKE_JNI_NATIVE_METHOD("isLoaded0","(JJJ)Z",mapped_is_loaded),
        MAKE_JNI_NATIVE_METHOD("load0","(JJ)V",mapped_load),
        MAKE_JNI_NATIVE_METHOD("force0","(Ljava/io/FileDescriptor;JJ)V",mapped_force)
    };
    jniRegisterNativeMethods(env,"java/nio/MappedByteBuffer",mapped,NELEM(mapped));
    JNINativeMethod dispatcher[]={MAKE_JNI_NATIVE_METHOD("size0","(Ljava/io/FileDescriptor;)J",channel_size),
        MAKE_JNI_NATIVE_METHOD("lock0","(Ljava/io/FileDescriptor;ZJJZ)I",channel_lock),
        MAKE_JNI_NATIVE_METHOD("release0","(Ljava/io/FileDescriptor;JJ)V",channel_release),
        MAKE_JNI_NATIVE_METHOD("read0","(Ljava/io/FileDescriptor;JI)I",FileDispatcherImpl_read0),
        MAKE_JNI_NATIVE_METHOD("pread0","(Ljava/io/FileDescriptor;JIJ)I",FileDispatcherImpl_pread0),
        MAKE_JNI_NATIVE_METHOD("readv0","(Ljava/io/FileDescriptor;JI)J",FileDispatcherImpl_readv0),
        MAKE_JNI_NATIVE_METHOD("write0","(Ljava/io/FileDescriptor;JI)I",FileDispatcherImpl_write0),
        MAKE_JNI_NATIVE_METHOD("pwrite0","(Ljava/io/FileDescriptor;JIJ)I",FileDispatcherImpl_pwrite0),
        MAKE_JNI_NATIVE_METHOD("writev0","(Ljava/io/FileDescriptor;JI)J",FileDispatcherImpl_writev0),
        MAKE_JNI_NATIVE_METHOD("force0","(Ljava/io/FileDescriptor;Z)I",FileDispatcherImpl_force0),
        MAKE_JNI_NATIVE_METHOD("truncate0","(Ljava/io/FileDescriptor;J)I",FileDispatcherImpl_truncate0),
        MAKE_JNI_NATIVE_METHOD("close0","(Ljava/io/FileDescriptor;)V",FileDispatcherImpl_close0),
        MAKE_JNI_NATIVE_METHOD("preClose0","(Ljava/io/FileDescriptor;)V",FileDispatcherImpl_preClose0),
        MAKE_JNI_NATIVE_METHOD("closeIntFD","(I)V",FileDispatcherImpl_closeIntFD)};
    jniRegisterNativeMethods(env,"sun/nio/ch/FileDispatcherImpl",dispatcher,NELEM(dispatcher));
    JNINativeMethod io[]={MAKE_JNI_NATIVE_METHOD("iovMax","()I",ioutil_iov_max),MAKE_JNI_NATIVE_METHOD("fdLimit","()I",ioutil_fd_limit),
        MAKE_JNI_NATIVE_METHOD("randomBytes","([B)Z",ioutil_random_bytes),MAKE_JNI_NATIVE_METHOD("fdVal","(Ljava/io/FileDescriptor;)I",ioutil_fd_val),
        MAKE_JNI_NATIVE_METHOD("setfdVal","(Ljava/io/FileDescriptor;I)V",ioutil_set_fd_val)};
    jniRegisterNativeMethods(env,"sun/nio/ch/IOUtil",io,NELEM(io));
    JNINativeMethod keys[]={MAKE_JNI_NATIVE_METHOD("init","(Ljava/io/FileDescriptor;)V",file_key_init)};
    jniRegisterNativeMethods(env,"sun/nio/ch/FileKey",keys,NELEM(keys));
    JNINativeMethod provider[]={MAKE_JNI_NATIVE_METHOD("position0","(Ljava/io/FileDescriptor;JZ)J",channel_position),
        MAKE_JNI_NATIVE_METHOD("size0","(Ljava/io/FileDescriptor;)J",channel_size)};
    jniRegisterNativeMethods(env,"sun/nio/fs/AndroDosFileSystemProvider",provider,NELEM(provider));
    JNINativeMethod threads[]={MAKE_JNI_NATIVE_METHOD("current","()J",channel_thread),MAKE_JNI_NATIVE_METHOD("signal","(J)V",channel_signal)};
    jniRegisterNativeMethods(env,"sun/nio/ch/NativeThread",threads,NELEM(threads));
    JNINativeMethod streams[]={
        NATIVE_METHOD(FileInputStream,length0,"()J"),
        NATIVE_METHOD(FileInputStream,position0,"()J"),
        NATIVE_METHOD(FileInputStream,skip0,"(J)J"),
        NATIVE_METHOD(FileInputStream,available0,"()I")
    };
    jniRegisterNativeMethods(env,"java/io/FileInputStream",streams,NELEM(streams));
    JNINativeMethod processes[]={MAKE_JNI_NATIVE_METHOD("initIDs","()V",UNIXProcess_initIDs),
        MAKE_JNI_NATIVE_METHOD("forkAndExec","([B[BI[BI[B[IZ)I",UNIXProcess_forkAndExec),
        MAKE_JNI_NATIVE_METHOD("waitForProcessExit","(I)I",UNIXProcess_waitForProcessExit),
        MAKE_JNI_NATIVE_METHOD("destroyProcess","(I)V",UNIXProcess_destroyProcess)};
    jniRegisterNativeMethods(env,"java/lang/UNIXProcess",processes,NELEM(processes));
    JNINativeMethod descriptors[]={NATIVE_METHOD(FileDescriptor,sync,"()V")};
    jniRegisterNativeMethods(env,"java/io/FileDescriptor",descriptors,NELEM(descriptors));
}
