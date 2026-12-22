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
#include "windows_path.hpp"
#include "guest_environment.hpp"
#include <nativehelper/ScopedPrimitiveArray.h>
#include "ScopedBytes.h"
#include <algorithm>

jint AndroDosOwnedWriteBytes(JNIEnv*,jobject,jobject,jint,jint);
namespace {
#define ADR_OS_CONSTANT(name,value) constexpr jint k##name=value;
#include "os-constants.inc"
#undef ADR_OS_CONSTANT
void OsConstants_initConstants(JNIEnv* env,jclass type) {
#define ADR_OS_CONSTANT(name,value) {auto field=env->GetStaticFieldID(type,#name,"I"); if(!field)return; env->SetStaticIntField(type,field,value);}
#include "os-constants.inc"
#undef ADR_OS_CONSTANT
}
void unsupported(JNIEnv* env,const char* operation) {
    adr_java::errno_exception(env,operation,kENOTSUP);
}
jlong Linux_sysconf(JNIEnv* env,jobject,jint name) {
    SYSTEM_INFO info{};GetNativeSystemInfo(&info);
    if(name==k_SC_PAGESIZE || name==k_SC_PAGE_SIZE)return info.dwPageSize;
    if(name==k_SC_NPROCESSORS_CONF)return GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if(name==k_SC_NPROCESSORS_ONLN) {
        DWORD_PTR process=0,system=0;
        if(!GetProcessAffinityMask(GetCurrentProcess(),&process,&system)) {
            adr_java::errno_exception(env,"sysconf",adr_java::error(GetLastError()));return -1;
        }
        return __builtin_popcountll(process);
    }
    adr_java::errno_exception(env,"sysconf",kEINVAL);return -1;
}
jlong epoch(FILETIME time) {
    ULARGE_INTEGER ticks{};ticks.LowPart=time.dwLowDateTime;ticks.HighPart=time.dwHighDateTime;
    return static_cast<jlong>(ticks.QuadPart/10000000ULL)-11644473600LL;
}
jobject file_metadata(JNIEnv* env,HANDLE handle,bool link=false) {
    BY_HANDLE_FILE_INFORMATION info{};FILE_BASIC_INFO basic{};FILE_STANDARD_INFO standard{};
    FILE_STORAGE_INFO storage{};
    if(!GetFileInformationByHandle(handle,&info) ||
       !GetFileInformationByHandleEx(handle,FileBasicInfo,&basic,sizeof(basic)) ||
       !GetFileInformationByHandleEx(handle,FileStandardInfo,&standard,sizeof(standard)) ||
       !GetFileInformationByHandleEx(handle,FileStorageInfo,&storage,sizeof(storage))) {
        adr_java::errno_exception(env,"stat",adr_java::error(GetLastError()));return nullptr;
    }
    // Query the admitted file handle. Volume-wide GetDiskFreeSpaceW requires
    // rights that the AppContainer deliberately does not have.
    const auto block_size=storage.PhysicalBytesPerSectorForPerformance;
    if(!block_size){adr_java::errno_exception(env,"stat storage geometry",kENOTSUP);return nullptr;}
    auto type=env->FindClass("android/system/StructStat");if(!type)return nullptr;
    auto constructor=env->GetMethodID(type,"<init>","(JJIJIIJJJJJJJ)V");if(!constructor)return nullptr;
    const bool directory=(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;
    // POSIX mode is a projection; Windows ACL checks remain authoritative.
    jint mode=(link?kS_IFLNK:directory?kS_IFDIR:kS_IFREG)|kS_IRUSR|kS_IRGRP|kS_IROTH;
    if(directory)mode|=kS_IXUSR|kS_IXGRP|kS_IXOTH;
    if(!(info.dwFileAttributes&FILE_ATTRIBUTE_READONLY))mode|=kS_IWUSR;
    ULARGE_INTEGER inode{};inode.HighPart=info.nFileIndexHigh;inode.LowPart=info.nFileIndexLow;
    ULARGE_INTEGER changed{};changed.QuadPart=basic.ChangeTime.QuadPart;
    FILETIME changed_time{changed.LowPart,changed.HighPart};
    auto result=env->NewObject(type,constructor,static_cast<jlong>(info.dwVolumeSerialNumber),
        static_cast<jlong>(inode.QuadPart),mode,static_cast<jlong>(info.nNumberOfLinks),
        static_cast<jint>(-1),static_cast<jint>(-1),static_cast<jlong>(0),static_cast<jlong>(standard.EndOfFile.QuadPart),
        epoch(info.ftLastAccessTime),epoch(info.ftLastWriteTime),epoch(changed_time),
        static_cast<jlong>(block_size),static_cast<jlong>((standard.AllocationSize.QuadPart+511)/512));
    env->DeleteLocalRef(type);return result;
}
jobject Linux_stat(JNIEnv* env,jobject,jstring name) {
    std::wstring path;if(!adr_java::path(env,name,path))return nullptr;
    const auto path_error=adr_java::absolute_path(path);
    if(path_error){adr_java::errno_exception(env,"stat",adr_java::error(path_error));return nullptr;}
    adr_java::File file;file.handle=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(file.handle==INVALID_HANDLE_VALUE){adr_java::errno_exception(env,"stat",adr_java::error(GetLastError()));return nullptr;}
    return file_metadata(env,file.handle);
}

// lstat: stat of the name itself. A Windows symbolic link (a reparse point
// with the symlink tag) is reported as a link; anything else as stat reports
// it (guest mounts hold no links of their own). Termux called it at start
// (matrix run 49181225572).
jobject Linux_lstat(JNIEnv* env,jobject,jstring name) {
    std::wstring path;if(!adr_java::path(env,name,path))return nullptr;
    const auto path_error=adr_java::absolute_path(path);
    if(path_error){adr_java::errno_exception(env,"lstat",adr_java::error(path_error));return nullptr;}
    adr_java::File file;file.handle=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file.handle==INVALID_HANDLE_VALUE){adr_java::errno_exception(env,"lstat",adr_java::error(GetLastError()));return nullptr;}
    FILE_ATTRIBUTE_TAG_INFO tag{};
    const bool link=GetFileInformationByHandleEx(file.handle,FileAttributeTagInfo,&tag,sizeof(tag)) &&
        (tag.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) && tag.ReparseTag==IO_REPARSE_TAG_SYMLINK;
    return file_metadata(env,file.handle,link);
}
// statvfs over the admitted handle of the path, as stat does: sizes of the
// file system that holds it (NtQueryVolumeInformationFile with
// FileFsFullSizeInformation needs no volume-wide rights), the block size is
// the allocation unit, the flags and name limit come from the volume
// (read-only volumes report ST_RDONLY). Windows has no inode counts: f_files
// and f_ffree are 0, as statvfs reports for file systems without them.
struct FsFullSize {LARGE_INTEGER total,caller_available,actual_available;ULONG sectors_per_unit,bytes_per_sector;};
jobject Linux_statvfs(JNIEnv* env,jobject,jstring name) {
    std::wstring path;if(!adr_java::path(env,name,path))return nullptr;
    const auto path_error=adr_java::absolute_path(path);
    if(path_error){adr_java::errno_exception(env,"statvfs",adr_java::error(path_error));return nullptr;}
    adr_java::File file;file.handle=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(file.handle==INVALID_HANDLE_VALUE){adr_java::errno_exception(env,"statvfs",adr_java::error(GetLastError()));return nullptr;}
    using Query=LONG(WINAPI*)(HANDLE,IO_STATUS_BLOCK*,void*,ULONG,ULONG);
    static const auto query=reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtQueryVolumeInformationFile"));
    FsFullSize size{};IO_STATUS_BLOCK status{};
    constexpr ULONG kFileFsFullSizeInformation=7;
    if(!query || query(file.handle,&status,&size,sizeof(size),kFileFsFullSizeInformation)<0 ||
       !size.sectors_per_unit || !size.bytes_per_sector) {
        adr_java::errno_exception(env,"statvfs",kENOTSUP);return nullptr;
    }
    DWORD serial=0,component=0,flags=0;
    if(!GetVolumeInformationByHandleW(file.handle,nullptr,0,&serial,&component,&flags,nullptr,0)) {
        adr_java::errno_exception(env,"statvfs",adr_java::error(GetLastError()));return nullptr;
    }
    const jlong block=static_cast<jlong>(size.sectors_per_unit)*size.bytes_per_sector;
    auto type=env->FindClass("android/system/StructStatVfs");if(!type)return nullptr;
    auto constructor=env->GetMethodID(type,"<init>","(JJJJJJJJJJJ)V");if(!constructor)return nullptr;
    auto result=env->NewObject(type,constructor,block,block,static_cast<jlong>(size.total.QuadPart),
        static_cast<jlong>(size.actual_available.QuadPart),static_cast<jlong>(size.caller_available.QuadPart),
        static_cast<jlong>(0),static_cast<jlong>(0),static_cast<jlong>(0),static_cast<jlong>(serial),
        static_cast<jlong>((flags&FILE_READ_ONLY_VOLUME)?kST_RDONLY:0),static_cast<jlong>(component));
    env->DeleteLocalRef(type);return result;
}

jboolean Linux_access(JNIEnv* env,jobject,jstring name,jint mode) {
    if(mode&~(kR_OK|kW_OK|kX_OK)){adr_java::errno_exception(env,"access",kEINVAL);return JNI_FALSE;}
    std::wstring path;if(!adr_java::path(env,name,path))return JNI_FALSE;
    DWORD rights=FILE_READ_ATTRIBUTES;
    if(mode&kR_OK)rights|=GENERIC_READ;if(mode&kW_OK)rights|=GENERIC_WRITE;if(mode&kX_OK)rights|=GENERIC_EXECUTE;
    adr_java::File file;file.handle=CreateFileW(path.c_str(),rights,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(file.handle==INVALID_HANDLE_VALUE){adr_java::errno_exception(env,"access",adr_java::error(GetLastError()));return JNI_FALSE;}
    return JNI_TRUE;
}
// App-private directories (A3, first part). Paths resolve exactly as stat and
// open do, including the read-only /system mount. Windows decides every
// write: the AppContainer's ACLs allow it only under the app's own data
// directory, so mkdir elsewhere fails with EACCES. The engine adds no rights.
// POSIX modes and owners do not exist on Windows; access comes from the
// directory ACL the AppContainer inherits, so chmod and chown only confirm
// that the path exists. Extended attributes are not offered (ENOTSUP).
bool data_path(JNIEnv* env,jstring name,const char* operation,std::wstring& path) {
    if(!adr_java::path(env,name,path))return false;
    const auto path_error=adr_java::absolute_path(path);
    if(path_error){adr_java::errno_exception(env,operation,adr_java::error(path_error));return false;}
    if(path.size()<3 || !iswalpha(path[0]) || path[1]!=L':' || path[2]!=L'\\') {
        adr_java::errno_exception(env,operation,kENOTSUP);return false;
    }
    path=L"\\\\?\\"+path;return true;
}
void Linux_mkdir(JNIEnv* env,jobject,jstring name,jint mode) {
    if(mode&~07777){adr_java::errno_exception(env,"mkdir",kEINVAL);return;}
    std::wstring path;if(!data_path(env,name,"mkdir",path))return;
    if(!CreateDirectoryW(path.c_str(),nullptr)) {
        const auto code=GetLastError();
        adr_java::errno_exception(env,"mkdir",code==ERROR_ALREADY_EXISTS || code==ERROR_FILE_EXISTS ? kEEXIST : adr_java::error(code));
    }
}
void existing_path(JNIEnv* env,jstring name,const char* operation) {
    std::wstring path;if(!data_path(env,name,operation,path))return;
    adr_java::File file;file.handle=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(file.handle==INVALID_HANDLE_VALUE)adr_java::errno_exception(env,operation,adr_java::error(GetLastError()));
}
void Linux_chmod(JNIEnv* env,jobject,jstring name,jint mode) {
    if(mode&~07777){adr_java::errno_exception(env,"chmod",kEINVAL);return;}
    existing_path(env,name,"chmod");
}
void Linux_chown(JNIEnv* env,jobject,jstring name,jint,jint){existing_path(env,name,"chown");}
int path_errno(DWORD code) {
    switch(code) {
    case ERROR_ALREADY_EXISTS:case ERROR_FILE_EXISTS:return kEEXIST;
    case ERROR_DIR_NOT_EMPTY:return kENOTEMPTY;
    case ERROR_DIRECTORY:return kENOTDIR;
    case ERROR_NOT_SAME_DEVICE:return kEXDEV;
    case ERROR_DISK_FULL:case ERROR_HANDLE_DISK_FULL:return kENOSPC;
    default:return adr_java::error(code);
    }
}
// rename replaces an existing file, as POSIX rename does (SharedPreferences
// and atomic-file writers depend on it).
void Linux_rename(JNIEnv* env,jobject,jstring from,jstring to) {
    std::wstring source,target;
    if(!data_path(env,from,"rename",source) || !data_path(env,to,"rename",target))return;
    if(!MoveFileExW(source.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING))adr_java::errno_exception(env,"rename",path_errno(GetLastError()));
}
bool is_directory(const std::wstring& path) {
    const auto attributes=GetFileAttributesW(path.c_str());
    return attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_DIRECTORY) && !(attributes&FILE_ATTRIBUTE_REPARSE_POINT);
}
// remove deletes a file or an empty directory; unlink a file only.
void Linux_remove(JNIEnv* env,jobject,jstring name) {
    std::wstring path;if(!data_path(env,name,"remove",path))return;
    const bool okay=is_directory(path)?RemoveDirectoryW(path.c_str())!=FALSE:DeleteFileW(path.c_str())!=FALSE;
    if(!okay)adr_java::errno_exception(env,"remove",path_errno(GetLastError()));
}
void Linux_unlink(JNIEnv* env,jobject,jstring name) {
    std::wstring path;if(!data_path(env,name,"unlink",path))return;
    if(is_directory(path)){adr_java::errno_exception(env,"unlink",kEISDIR);return;}
    if(!DeleteFileW(path.c_str()))adr_java::errno_exception(env,"unlink",path_errno(GetLastError()));
}
void Linux_setxattr(JNIEnv* env,jobject,jstring,jstring,jbyteArray,jint){unsupported(env,"setxattr");}
jbyteArray Linux_getxattr(JNIEnv* env,jobject,jstring,jstring){unsupported(env,"getxattr");return nullptr;}
jint Linux_writeBytes(JNIEnv* env,jobject,jobject java_fd,jobject data,jint offset,jint count) {
    if(!java_fd || !data){jniThrowNullPointerException(env,"standard stream write");return -1;}
    auto type=env->FindClass("java/io/FileDescriptor");if(!type)return -1;
    if(!env->IsInstanceOf(java_fd,type)){env->DeleteLocalRef(type);jniThrowException(env,"java/lang/IllegalArgumentException","Invalid descriptor object");return -1;}
    auto field=env->GetFieldID(type,"descriptor","I");if(!field)return -1;
    const auto descriptor=env->GetIntField(java_fd,field);env->DeleteLocalRef(type);
    if(descriptor!=1 && descriptor!=2)return AndroDosOwnedWriteBytes(env,java_fd,data,offset,count);  // owned files
    const auto raw=_get_osfhandle(descriptor);
    if(raw==-1){adr_java::errno_exception(env,"write",kEBADF);return -1;}
    auto bytes_class=env->FindClass("[B");if(!bytes_class)return -1;
    jlong capacity=-1;
    if(env->IsInstanceOf(data,bytes_class))capacity=env->GetArrayLength(static_cast<jarray>(data));
    else {
        auto buffer_class=env->FindClass("java/nio/ByteBuffer");if(!buffer_class)return -1;
        if(env->IsInstanceOf(data,buffer_class))capacity=env->GetDirectBufferCapacity(data);
        env->DeleteLocalRef(buffer_class);
    }
    env->DeleteLocalRef(bytes_class);
    if(env->ExceptionCheck())return -1;
    if(capacity<0 || offset<0 || count<0 || static_cast<jlong>(offset)+count>capacity) {
        jniThrowException(env,"java/lang/ArrayIndexOutOfBoundsException","Invalid standard stream buffer range");return -1;
    }
    if(count==0)return 0;
    ScopedBytesRO bytes(env,data);if(!bytes.get())return -1;
    // One critical section for the whole buffer, under the C runtime's stderr
    // lock: native writers (libbase/liblog loggers, the app's liblog) hold it
    // for each of their lines, so a Java line (HostLineOutput: one write per
    // complete line) and a native line never cut each other (run 49532401665).
    jint done=0;DWORD error=ERROR_SUCCESS;
    _lock_file(stderr);
    std::fflush(stderr);
    while(done<count) {
        DWORD written=0;
        if(!WriteFile(reinterpret_cast<HANDLE>(raw),bytes.get()+offset+done,static_cast<DWORD>(std::min(count-done,1024*1024)),&written,nullptr)){error=GetLastError();break;}
        if(written==0)break;
        done+=static_cast<jint>(written);
    }
    _unlock_file(stderr);
    if(done==0 && error!=ERROR_SUCCESS) {
        adr_java::errno_exception(env,"write",error==ERROR_BROKEN_PIPE || error==ERROR_NO_DATA ? kEPIPE : adr_java::error(error));return -1;
    }
    return done;
}
// Android identity of the single application in this engine process:
// Process.FIRST_APPLICATION_UID (user 0, app id 10000). It is an Android-side
// value only (UserHandle, ApplicationInfo.uid, Binder calling identity) and
// grants nothing on Windows, where the AppContainer SID is the boundary.
// Per-app values assigned by the manager come with multi-app data sharing.
constexpr jint kApplicationUid=10000;
jint Linux_nativeGetuid() {return kApplicationUid;}
jint Linux_nativeGettid() {return static_cast<jint>(GetCurrentThreadId());}
jint Linux_nativeGetpid() {return static_cast<jint>(GetCurrentProcessId());}
// The app's passwd entry, as bionic's getpwuid gives it for an app id
// (grp_pwd.cpp, app_id_to_passwd): user 0's u0_a<n>, home /data, shell
// /bin/sh. No Windows account name reaches the app (user.name).
jobject Linux_getpwuid(JNIEnv* env,jobject,jint uid) {
    if(uid!=kApplicationUid){adr_java::errno_exception(env,"getpwuid",kENOENT);return nullptr;}
    auto type=env->FindClass("android/system/StructPasswd");if(!type)return nullptr;
    auto constructor=env->GetMethodID(type,"<init>","(Ljava/lang/String;IILjava/lang/String;Ljava/lang/String;)V");
    if(!constructor)return nullptr;
    char name[32]{};std::snprintf(name,sizeof(name),"u0_a%d",static_cast<int>(kApplicationUid-10000));
    jstring values[]={env->NewStringUTF(name),env->NewStringUTF("/data"),env->NewStringUTF("/bin/sh")};
    if(env->ExceptionCheck())return nullptr;
    auto result=env->NewObject(type,constructor,values[0],kApplicationUid,kApplicationUid,values[1],values[2]);
    for(auto value:values)env->DeleteLocalRef(value);env->DeleteLocalRef(type);return result;
}
// UTF-8 to and from Java strings, for the app's environment.
bool utf8(JNIEnv* env,jstring value,std::string& result) {
    const auto* data=env->GetStringChars(value,nullptr);if(!data)return false;
    const std::wstring wide(reinterpret_cast<const wchar_t*>(data),env->GetStringLength(value));env->ReleaseStringChars(value,data);
    if(wide.empty()){result.clear();return true;}
    const int bytes=WideCharToMultiByte(CP_UTF8,0,wide.data(),static_cast<int>(wide.size()),nullptr,0,nullptr,nullptr);
    if(bytes<=0){jniThrowException(env,"java/lang/IllegalArgumentException","Invalid environment text");return false;}
    result.assign(static_cast<size_t>(bytes),'\0');
    WideCharToMultiByte(CP_UTF8,0,wide.data(),static_cast<int>(wide.size()),result.data(),bytes,nullptr,nullptr);
    return true;
}
jstring java_string(JNIEnv* env,const char* text) {
    const int count=MultiByteToWideChar(CP_UTF8,0,text,-1,nullptr,0);
    if(count<=1)return env->NewString(nullptr,0);
    std::vector<wchar_t> wide(static_cast<size_t>(count));MultiByteToWideChar(CP_UTF8,0,text,-1,wide.data(),count);
    return env->NewString(reinterpret_cast<const jchar*>(wide.data()),static_cast<jsize>(count-1));
}
// getenv, setenv and unsetenv act on the app's environment
// (guest_environment.hpp: an Android app process's, kept by the VM module),
// never on this process's Windows environment block, which holds the
// engine's host values. As POSIX: EINVAL for an empty name or one with '=',
// and an existing value is kept when overwrite is false.
bool environment_name(JNIEnv* env,jstring name,std::string& key) {
    if(!name){jniThrowNullPointerException(env,"environment name");return false;}
    if(!utf8(env,name,key))return false;
    if(key.find('\0')!=std::string::npos){jniThrowException(env,"java/lang/IllegalArgumentException","Invalid environment name");return false;}
    return true;
}
jstring Linux_getenv(JNIEnv* env,jobject,jstring name) {
    std::string key;if(!environment_name(env,name,key))return nullptr;
    if(key.empty() || key.find('=')!=std::string::npos){jniThrowException(env,"java/lang/IllegalArgumentException","Invalid environment name");return nullptr;}
    const auto& api=adr_guest_environment::api();
    const char* value=api.table?adr_guest_environment::find(api.table(),key.c_str()):nullptr;
    return value?java_string(env,value):nullptr;
}
void Linux_setenv(JNIEnv* env,jobject,jstring name,jstring value,jboolean overwrite) {
    if(!name || !value){jniThrowNullPointerException(env,"environment");return;}
    std::string key,content;if(!environment_name(env,name,key) || !utf8(env,value,content))return;
    if(key.empty() || key.find('=')!=std::string::npos || content.find('\0')!=std::string::npos){adr_java::errno_exception(env,"setenv",kEINVAL);return;}
    const auto& api=adr_guest_environment::api();
    if(!api.set){adr_java::errno_exception(env,"setenv",kENOMEM);return;}
    if(const int error=api.set(key.c_str(),content.c_str(),overwrite?1:0))adr_java::errno_exception(env,"setenv",error==EINVAL?kEINVAL:kENOMEM);
}
void Linux_unsetenv(JNIEnv* env,jobject,jstring name) {
    std::string key;if(!environment_name(env,name,key))return;
    if(key.empty() || key.find('=')!=std::string::npos){adr_java::errno_exception(env,"unsetenv",kEINVAL);return;}
    const auto& api=adr_guest_environment::api();
    if(!api.set){adr_java::errno_exception(env,"unsetenv",kENOMEM);return;}
    if(const int error=api.set(key.c_str(),nullptr,0))adr_java::errno_exception(env,"unsetenv",error==EINVAL?kEINVAL:kENOMEM);
}
// The kernel identity an app sees, as the C library's uname gives it
// (bionic_runtime.cpp): Linux, host name "localhost" as on a device. Neither
// the computer's name nor its Windows version reaches the app.
jobject Linux_uname(JNIEnv* env,jobject) {
    auto type=env->FindClass("android/system/StructUtsname");if(!type)return nullptr;
    auto constructor=env->GetMethodID(type,"<init>","(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V");
    if(!constructor)return nullptr;
    jstring values[]={env->NewStringUTF("Linux"),env->NewStringUTF("localhost"),
        env->NewStringUTF("6.6.0-androdos"),env->NewStringUTF("#1 SMP PREEMPT"),env->NewStringUTF("x86_64")};
    if(env->ExceptionCheck())return nullptr;
    auto result=env->NewObject(type,constructor,values[0],values[1],values[2],values[3],values[4]);
    for(auto value:values)env->DeleteLocalRef(value);env->DeleteLocalRef(type);return result;
}
JNINativeMethod methods[]={
    NATIVE_METHOD(Linux,writeBytes,"(Ljava/io/FileDescriptor;Ljava/lang/Object;II)I"),
    NATIVE_METHOD(Linux,sysconf,"(I)J"),
    NATIVE_METHOD(Linux,stat,"(Ljava/lang/String;)Landroid/system/StructStat;"),
    NATIVE_METHOD(Linux,lstat,"(Ljava/lang/String;)Landroid/system/StructStat;"),
    NATIVE_METHOD(Linux,statvfs,"(Ljava/lang/String;)Landroid/system/StructStatVfs;"),
    NATIVE_METHOD(Linux,access,"(Ljava/lang/String;I)Z"),
    NATIVE_METHOD(Linux,mkdir,"(Ljava/lang/String;I)V"),
    NATIVE_METHOD(Linux,chmod,"(Ljava/lang/String;I)V"),
    NATIVE_METHOD(Linux,chown,"(Ljava/lang/String;II)V"),
    NATIVE_METHOD(Linux,rename,"(Ljava/lang/String;Ljava/lang/String;)V"),
    NATIVE_METHOD(Linux,remove,"(Ljava/lang/String;)V"),
    NATIVE_METHOD(Linux,unlink,"(Ljava/lang/String;)V"),
    NATIVE_METHOD(Linux,setxattr,"(Ljava/lang/String;Ljava/lang/String;[BI)V"),
    NATIVE_METHOD(Linux,getxattr,"(Ljava/lang/String;Ljava/lang/String;)[B"),
    CRITICAL_NATIVE_METHOD(Linux,nativeGetuid,"()I"),
    CRITICAL_NATIVE_METHOD(Linux,nativeGettid,"()I"),
    CRITICAL_NATIVE_METHOD(Linux,nativeGetpid,"()I"),
    NATIVE_METHOD(Linux,getpwuid,"(I)Landroid/system/StructPasswd;"),
    NATIVE_METHOD(Linux,getenv,"(Ljava/lang/String;)Ljava/lang/String;"),
    NATIVE_METHOD(Linux,setenv,"(Ljava/lang/String;Ljava/lang/String;Z)V"),
    NATIVE_METHOD(Linux,unsetenv,"(Ljava/lang/String;)V"),
    NATIVE_METHOD(Linux,uname,"()Landroid/system/StructUtsname;")
};
}
jobject AndroDosStatFileHandle(JNIEnv* env,HANDLE handle) {return file_metadata(env,handle);}
void AndroDosRegisterOwnedFiles(JNIEnv*);
void AndroDosRegisterOwnedSockets(JNIEnv*);
void AndroDosRegisterMoreLinux(JNIEnv*);
void register_libcore_io_Linux(JNIEnv* env) {
    jniRegisterNativeMethods(env,"libcore/io/Linux",methods,NELEM(methods));
    AndroDosRegisterOwnedFiles(env);
    AndroDosRegisterOwnedSockets(env);
    if(!env->ExceptionCheck())AndroDosRegisterMoreLinux(env);
}

void register_android_system_OsConstants(JNIEnv* env) {
    JNINativeMethod constants[]={NATIVE_METHOD(OsConstants,initConstants,"()V")};
    jniRegisterNativeMethods(env,"android/system/OsConstants",constants,NELEM(constants));
}
