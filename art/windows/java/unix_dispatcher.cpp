// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// java.nio.file's default provider (the original sun.nio.fs.LinuxFileSystemProvider)
// over the engine's libcore file natives. The original UnixNativeDispatcher,
// LinuxNativeDispatcher and UnixCopyFile Java code is unchanged; only their
// natives are the host's. Every path operation is the libcore operation an
// app reaches through android.system.Os (Libcore.rawOs: os_bootstrap.cpp,
// owned_files.cpp) or java.io.File (file_system.cpp), so a java.nio.file name
// resolves, is admitted and is refused exactly as there: guest names over the
// mounts of the runtime directory, writes only where Windows lets the
// AppContainer write, descriptors that are owned file IDs, never handles. An
// android.system.ErrnoException becomes the dispatcher's UnixException with
// the same errno. Operations libcore does not offer either (links, mount
// table, extended attributes) fail as a file system without them does.
#include <windows.h>
#include <jni.h>
#include <nativehelper/JNIHelp.h>
#include <nativehelper/jni_macros.h>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
namespace {
#define ADR_OS_CONSTANT(name,value) constexpr jint k##name=value;
#include "os-constants.inc"
#undef ADR_OS_CONSTANT
struct Ids {
    jclass os=nullptr,libcore=nullptr,errno_type=nullptr,unix_exception=nullptr,descriptor=nullptr,file=nullptr,dispatcher=nullptr;
    jfieldID raw_os=nullptr,errno_value=nullptr;
    jmethodID unix_init=nullptr,descriptor_init=nullptr,descriptor_get=nullptr,descriptor_set=nullptr,
        file_init=nullptr,file_list=nullptr,file_canonical=nullptr,file_set_modified=nullptr,close_int=nullptr;
    jmethodID stat=nullptr,lstat=nullptr,fstat=nullptr,access=nullptr,mkdir=nullptr,rename=nullptr,remove=nullptr,unlink=nullptr,
        chmod=nullptr,chown=nullptr,open=nullptr,statvfs=nullptr,read=nullptr,write=nullptr,strerror=nullptr,getpwuid=nullptr;
    // android.system.StructStat, StructTimespec, StructStatVfs, StructPasswd.
    jfieldID st_dev,st_ino,st_mode,st_nlink,st_uid,st_gid,st_rdev,st_size,st_atim,st_mtim,st_ctim,tv_sec,tv_nsec;
    jfieldID f_frsize,f_blocks,f_bfree,f_bavail,pw_name;
    // sun.nio.fs.UnixFileAttributes and UnixFileStoreAttributes.
    jfieldID a_mode,a_ino,a_dev,a_rdev,a_nlink,a_uid,a_gid,a_size,a_atime_sec,a_atime_nsec,a_mtime_sec,a_mtime_nsec,a_ctime_sec,a_ctime_nsec;
    jfieldID s_frsize,s_blocks,s_bfree,s_bavail;
} ids;
bool ready=false;

jclass global_class(JNIEnv* env,const char* name) {
    auto local=env->FindClass(name);if(!local)return nullptr;
    auto result=static_cast<jclass>(env->NewGlobalRef(local));env->DeleteLocalRef(local);return result;
}
jfieldID field(JNIEnv* env,const char* type,const char* name,const char* signature) {
    auto local=env->FindClass(type);if(!local)return nullptr;
    auto result=env->GetFieldID(local,name,signature);env->DeleteLocalRef(local);return result;
}
bool resolve(JNIEnv* env) {
    if(ready)return true;
    auto& i=ids;
    if(!(i.os=global_class(env,"libcore/io/Os")) || !(i.libcore=global_class(env,"libcore/io/Libcore")) ||
       !(i.errno_type=global_class(env,"android/system/ErrnoException")) || !(i.unix_exception=global_class(env,"sun/nio/fs/UnixException")) ||
       !(i.descriptor=global_class(env,"java/io/FileDescriptor")) || !(i.file=global_class(env,"java/io/File")) ||
       !(i.dispatcher=global_class(env,"sun/nio/ch/FileDispatcherImpl")))return false;
    if(!(i.raw_os=env->GetStaticFieldID(i.libcore,"rawOs","Llibcore/io/Os;")) ||
       !(i.errno_value=env->GetFieldID(i.errno_type,"errno","I")) ||
       !(i.unix_init=env->GetMethodID(i.unix_exception,"<init>","(I)V")) ||
       !(i.descriptor_init=env->GetMethodID(i.descriptor,"<init>","()V")) ||
       !(i.descriptor_get=env->GetMethodID(i.descriptor,"getInt$","()I")) ||
       !(i.descriptor_set=env->GetMethodID(i.descriptor,"setInt$","(I)V")) ||
       !(i.file_init=env->GetMethodID(i.file,"<init>","(Ljava/lang/String;)V")) ||
       !(i.file_list=env->GetMethodID(i.file,"list","()[Ljava/lang/String;")) ||
       !(i.file_canonical=env->GetMethodID(i.file,"getCanonicalPath","()Ljava/lang/String;")) ||
       !(i.file_set_modified=env->GetMethodID(i.file,"setLastModified","(J)Z")))return false;
    constexpr const char* kStat="Landroid/system/StructStat;";
    if(!(i.stat=env->GetMethodID(i.os,"stat",(std::string("(Ljava/lang/String;)")+kStat).c_str())) ||
       !(i.lstat=env->GetMethodID(i.os,"lstat",(std::string("(Ljava/lang/String;)")+kStat).c_str())) ||
       !(i.fstat=env->GetMethodID(i.os,"fstat",(std::string("(Ljava/io/FileDescriptor;)")+kStat).c_str())) ||
       !(i.access=env->GetMethodID(i.os,"access","(Ljava/lang/String;I)Z")) ||
       !(i.mkdir=env->GetMethodID(i.os,"mkdir","(Ljava/lang/String;I)V")) ||
       !(i.rename=env->GetMethodID(i.os,"rename","(Ljava/lang/String;Ljava/lang/String;)V")) ||
       !(i.remove=env->GetMethodID(i.os,"remove","(Ljava/lang/String;)V")) ||
       !(i.unlink=env->GetMethodID(i.os,"unlink","(Ljava/lang/String;)V")) ||
       !(i.chmod=env->GetMethodID(i.os,"chmod","(Ljava/lang/String;I)V")) ||
       !(i.chown=env->GetMethodID(i.os,"chown","(Ljava/lang/String;II)V")) ||
       !(i.open=env->GetMethodID(i.os,"open","(Ljava/lang/String;II)Ljava/io/FileDescriptor;")) ||
       !(i.statvfs=env->GetMethodID(i.os,"statvfs","(Ljava/lang/String;)Landroid/system/StructStatVfs;")) ||
       !(i.read=env->GetMethodID(i.os,"read","(Ljava/io/FileDescriptor;[BII)I")) ||
       !(i.write=env->GetMethodID(i.os,"write","(Ljava/io/FileDescriptor;[BII)I")) ||
       !(i.strerror=env->GetMethodID(i.os,"strerror","(I)Ljava/lang/String;")) ||
       !(i.getpwuid=env->GetMethodID(i.os,"getpwuid","(I)Landroid/system/StructPasswd;")))return false;
    constexpr const char* S="android/system/StructStat";constexpr const char* T="android/system/StructTimespec";
    constexpr const char* V="android/system/StructStatVfs";constexpr const char* A="sun/nio/fs/UnixFileAttributes";
    constexpr const char* F="sun/nio/fs/UnixFileStoreAttributes";constexpr const char* TS="Landroid/system/StructTimespec;";
    const struct {jfieldID* id;const char* type;const char* name;const char* signature;} fields[]={
        {&i.st_dev,S,"st_dev","J"},{&i.st_ino,S,"st_ino","J"},{&i.st_mode,S,"st_mode","I"},{&i.st_nlink,S,"st_nlink","J"},
        {&i.st_uid,S,"st_uid","I"},{&i.st_gid,S,"st_gid","I"},{&i.st_rdev,S,"st_rdev","J"},{&i.st_size,S,"st_size","J"},
        {&i.st_atim,S,"st_atim",TS},{&i.st_mtim,S,"st_mtim",TS},{&i.st_ctim,S,"st_ctim",TS},
        {&i.tv_sec,T,"tv_sec","J"},{&i.tv_nsec,T,"tv_nsec","J"},
        {&i.f_frsize,V,"f_frsize","J"},{&i.f_blocks,V,"f_blocks","J"},{&i.f_bfree,V,"f_bfree","J"},{&i.f_bavail,V,"f_bavail","J"},
        {&i.pw_name,"android/system/StructPasswd","pw_name","Ljava/lang/String;"},
        {&i.a_mode,A,"st_mode","I"},{&i.a_ino,A,"st_ino","J"},{&i.a_dev,A,"st_dev","J"},{&i.a_rdev,A,"st_rdev","J"},
        {&i.a_nlink,A,"st_nlink","I"},{&i.a_uid,A,"st_uid","I"},{&i.a_gid,A,"st_gid","I"},{&i.a_size,A,"st_size","J"},
        {&i.a_atime_sec,A,"st_atime_sec","J"},{&i.a_atime_nsec,A,"st_atime_nsec","J"},{&i.a_mtime_sec,A,"st_mtime_sec","J"},
        {&i.a_mtime_nsec,A,"st_mtime_nsec","J"},{&i.a_ctime_sec,A,"st_ctime_sec","J"},{&i.a_ctime_nsec,A,"st_ctime_nsec","J"},
        {&i.s_frsize,F,"f_frsize","J"},{&i.s_blocks,F,"f_blocks","J"},{&i.s_bfree,F,"f_bfree","J"},{&i.s_bavail,F,"f_bavail","J"}};
    for(const auto& f:fields)if(!(*f.id=field(env,f.type,f.name,f.signature)))return false;
    ready=true;return true;
}
jobject os(JNIEnv* env) {return env->GetStaticObjectField(ids.libcore,ids.raw_os);}
void throw_unix(JNIEnv* env,jint code) {
    auto exception=static_cast<jthrowable>(env->NewObject(ids.unix_exception,ids.unix_init,code));
    if(exception){env->Throw(exception);env->DeleteLocalRef(exception);}
}
// True when the libcore call failed; its ErrnoException becomes a UnixException
// with the same errno. Any other exception (an invalid guest name) stays.
bool failed(JNIEnv* env) {
    if(!env->ExceptionCheck())return false;
    // JNI calls need the exception cleared first; any other one is rethrown.
    auto thrown=env->ExceptionOccurred();env->ExceptionClear();
    if(env->IsInstanceOf(thrown,ids.errno_type))throw_unix(env,env->GetIntField(thrown,ids.errno_value));
    else env->Throw(thrown);
    env->DeleteLocalRef(thrown);return true;
}
// The dispatcher's NUL-terminated name (UnixPath bytes, sun.jnu.encoding UTF-8)
// as the String libcore's natives take.
jstring name(JNIEnv* env,jlong address) {
    if(!address){jniThrowNullPointerException(env,"path");return nullptr;}
    const char* bytes=reinterpret_cast<const char*>(address);
    const size_t length=std::strlen(bytes);
    if(length>32767){throw_unix(env,kENAMETOOLONG);return nullptr;}
    std::wstring wide;
    if(length) {
        const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes,static_cast<int>(length),nullptr,0);
        if(count<=0){throw_unix(env,kEINVAL);return nullptr;}
        wide.resize(count);
        MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes,static_cast<int>(length),wide.data(),count);
    }
    return env->NewString(reinterpret_cast<const jchar*>(wide.data()),static_cast<jsize>(wide.size()));
}
jbyteArray utf8(JNIEnv* env,jstring value) {
    if(!value)return nullptr;
    const jsize length=env->GetStringLength(value);
    auto chars=env->GetStringChars(value,nullptr);if(!chars)return nullptr;
    const auto* wide=reinterpret_cast<const wchar_t*>(chars);
    const int count=length?WideCharToMultiByte(CP_UTF8,0,wide,length,nullptr,0,nullptr,nullptr):0;
    std::string bytes(count>0?count:0,'\0');
    if(count>0)WideCharToMultiByte(CP_UTF8,0,wide,length,bytes.data(),count,nullptr,nullptr);
    env->ReleaseStringChars(value,chars);
    auto result=env->NewByteArray(static_cast<jsize>(bytes.size()));
    if(result)env->SetByteArrayRegion(result,0,static_cast<jsize>(bytes.size()),reinterpret_cast<const jbyte*>(bytes.data()));
    return result;
}
jobject descriptor(JNIEnv* env,jint fd) {
    auto result=env->NewObject(ids.descriptor,ids.descriptor_init);
    if(result)env->CallVoidMethod(result,ids.descriptor_set,fd);
    return result;
}
void time_fields(JNIEnv* env,jobject stat,jfieldID spec,jobject attrs,jfieldID sec,jfieldID nsec) {
    auto value=env->GetObjectField(stat,spec);
    env->SetLongField(attrs,sec,value?env->GetLongField(value,ids.tv_sec):0);
    env->SetLongField(attrs,nsec,value?env->GetLongField(value,ids.tv_nsec):0);
    env->DeleteLocalRef(value);
}
void copy_stat(JNIEnv* env,jobject stat,jobject attrs) {
    auto& i=ids;
    env->SetIntField(attrs,i.a_mode,env->GetIntField(stat,i.st_mode));
    env->SetLongField(attrs,i.a_ino,env->GetLongField(stat,i.st_ino));
    env->SetLongField(attrs,i.a_dev,env->GetLongField(stat,i.st_dev));
    env->SetLongField(attrs,i.a_rdev,env->GetLongField(stat,i.st_rdev));
    env->SetIntField(attrs,i.a_nlink,static_cast<jint>(env->GetLongField(stat,i.st_nlink)));
    env->SetIntField(attrs,i.a_uid,env->GetIntField(stat,i.st_uid));
    env->SetIntField(attrs,i.a_gid,env->GetIntField(stat,i.st_gid));
    env->SetLongField(attrs,i.a_size,env->GetLongField(stat,i.st_size));
    time_fields(env,stat,i.st_atim,attrs,i.a_atime_sec,i.a_atime_nsec);
    time_fields(env,stat,i.st_mtim,attrs,i.a_mtime_sec,i.a_mtime_nsec);
    time_fields(env,stat,i.st_ctim,attrs,i.a_ctime_sec,i.a_ctime_nsec);
}
// stat/lstat of a name: the StructStat, or null with a UnixException pending.
jobject stat_name(JNIEnv* env,jlong address,jmethodID method) {
    auto path=name(env,address);if(!path)return nullptr;
    auto self=os(env);auto result=env->CallObjectMethod(self,method,path);
    env->DeleteLocalRef(self);env->DeleteLocalRef(path);
    if(failed(env))return nullptr;
    return result;
}
// A void libcore call on one name with up to two int arguments.
void path_call(JNIEnv* env,jlong address,jmethodID method,int arguments,jint first=0,jint second=0) {
    auto path=name(env,address);if(!path)return;
    auto self=os(env);
    if(arguments==0)env->CallVoidMethod(self,method,path);
    else if(arguments==1)env->CallVoidMethod(self,method,path,first);
    else env->CallVoidMethod(self,method,path,first,second);
    env->DeleteLocalRef(self);env->DeleteLocalRef(path);failed(env);
}

jint UnixNativeDispatcher_init(JNIEnv* env,jclass) {
    // No *at calls, futimes or birth time: the original then uses the path
    // forms (UnixDirectoryStream, utimes), which are the ones libcore has.
    if(!resolve(env) && !env->ExceptionCheck())jniThrowException(env,"java/lang/LinkageError","UnixNativeDispatcher host natives");
    return 0;
}
// The working directory of an app process is the guest root "/" (user.dir,
// System_specialProperties in native-bootstrap.patch); relative names resolve
// there in libcore's natives too.
jbyteArray UnixNativeDispatcher_getcwd(JNIEnv* env,jclass) {
    auto result=env->NewByteArray(1);const jbyte root='/';
    if(result)env->SetByteArrayRegion(result,0,1,&root);
    return result;
}
jint UnixNativeDispatcher_open0(JNIEnv* env,jclass,jlong address,jint flags,jint mode) {
    auto path=name(env,address);if(!path)return -1;
    auto self=os(env);auto fd=env->CallObjectMethod(self,ids.open,path,flags,mode);
    env->DeleteLocalRef(self);env->DeleteLocalRef(path);
    if(failed(env))return -1;
    const jint result=env->CallIntMethod(fd,ids.descriptor_get);env->DeleteLocalRef(fd);return result;
}
// close(2) of a descriptor ID: as FileDispatcherImpl.closeIntFD (owned_files.cpp); errors are ignored, as the original does.
void UnixNativeDispatcher_close(JNIEnv* env,jclass,jint fd) {
    if(!ready)return;
    // Looked up at first use: it initializes FileDispatcherImpl.
    if(!ids.close_int && !(ids.close_int=env->GetStaticMethodID(ids.dispatcher,"closeIntFD","(I)V"))){env->ExceptionClear();return;}
    env->CallStaticVoidMethod(ids.dispatcher,ids.close_int,fd);
    if(env->ExceptionCheck())env->ExceptionClear();
}
void UnixNativeDispatcher_link0(JNIEnv* env,jclass,jlong,jlong) {throw_unix(env,kEPERM);}
void UnixNativeDispatcher_symlink0(JNIEnv* env,jclass,jlong,jlong) {throw_unix(env,kEPERM);}
void UnixNativeDispatcher_unlink0(JNIEnv* env,jclass,jlong address) {path_call(env,address,ids.unlink,0);}
void UnixNativeDispatcher_rename0(JNIEnv* env,jclass,jlong from,jlong to) {
    auto source=name(env,from);if(!source)return;
    auto target=name(env,to);if(!target){env->DeleteLocalRef(source);return;}
    auto self=os(env);env->CallVoidMethod(self,ids.rename,source,target);
    env->DeleteLocalRef(self);env->DeleteLocalRef(source);env->DeleteLocalRef(target);failed(env);
}
void UnixNativeDispatcher_mkdir0(JNIEnv* env,jclass,jlong address,jint mode) {path_call(env,address,ids.mkdir,1,mode);}
// rmdir: a directory only (ENOTDIR otherwise), removed as libcore's remove does.
void UnixNativeDispatcher_rmdir0(JNIEnv* env,jclass,jlong address) {
    auto stat=stat_name(env,address,ids.lstat);if(!stat)return;
    const jint mode=env->GetIntField(stat,ids.st_mode);env->DeleteLocalRef(stat);
    if((mode&kS_IFMT)!=kS_IFDIR){throw_unix(env,kENOTDIR);return;}
    path_call(env,address,ids.remove,0);
}
// The guest file system holds no links of its own (lstat reports a Windows
// symbolic link as one, which libcore cannot read): EINVAL for every other
// name, as readlink answers for a file that is not a link.
jbyteArray UnixNativeDispatcher_readlink0(JNIEnv* env,jclass,jlong address) {
    auto stat=stat_name(env,address,ids.lstat);if(!stat)return nullptr;
    const jint mode=env->GetIntField(stat,ids.st_mode);env->DeleteLocalRef(stat);
    throw_unix(env,(mode&kS_IFMT)==kS_IFLNK?kENOTSUP:kEINVAL);return nullptr;
}
// realpath: the name must exist (stat's errors), and its canonical guest name
// is java.io.File's (file_system.cpp canonicalize0), never a host path.
jbyteArray UnixNativeDispatcher_realpath0(JNIEnv* env,jclass,jlong address) {
    auto stat=stat_name(env,address,ids.stat);if(!stat)return nullptr;
    env->DeleteLocalRef(stat);
    auto path=name(env,address);if(!path)return nullptr;
    auto file=env->NewObject(ids.file,ids.file_init,path);env->DeleteLocalRef(path);if(!file)return nullptr;
    auto canonical=static_cast<jstring>(env->CallObjectMethod(file,ids.file_canonical));env->DeleteLocalRef(file);
    if(env->ExceptionCheck()){env->ExceptionClear();throw_unix(env,kEIO);return nullptr;}
    auto result=utf8(env,canonical);env->DeleteLocalRef(canonical);return result;
}
void UnixNativeDispatcher_stat0(JNIEnv* env,jclass,jlong address,jobject attrs) {
    auto stat=stat_name(env,address,ids.stat);if(!stat)return;
    copy_stat(env,stat,attrs);env->DeleteLocalRef(stat);
}
// stat1: the mode, or 0 when stat fails (no exception), as the original.
jint UnixNativeDispatcher_stat1(JNIEnv* env,jclass,jlong address) {
    auto stat=stat_name(env,address,ids.stat);
    if(!stat){env->ExceptionClear();return 0;}
    const jint mode=env->GetIntField(stat,ids.st_mode);env->DeleteLocalRef(stat);return mode;
}
void UnixNativeDispatcher_lstat0(JNIEnv* env,jclass,jlong address,jobject attrs) {
    auto stat=stat_name(env,address,ids.lstat);if(!stat)return;
    copy_stat(env,stat,attrs);env->DeleteLocalRef(stat);
}
jobject fstat_descriptor(JNIEnv* env,jint fd) {
    auto object=descriptor(env,fd);if(!object)return nullptr;
    auto self=os(env);auto stat=env->CallObjectMethod(self,ids.fstat,object);
    env->DeleteLocalRef(self);env->DeleteLocalRef(object);
    if(failed(env))return nullptr;
    return stat;
}
void UnixNativeDispatcher_fstat(JNIEnv* env,jclass,jint fd,jobject attrs) {
    auto stat=fstat_descriptor(env,fd);if(!stat)return;
    copy_stat(env,stat,attrs);env->DeleteLocalRef(stat);
}
// POSIX owners and modes are libcore's projection (Windows ACLs decide):
// chown and chmod confirm the name, as Os.chown/Os.chmod do; the descriptor
// forms confirm the descriptor.
void UnixNativeDispatcher_chown0(JNIEnv* env,jclass,jlong address,jint uid,jint gid) {path_call(env,address,ids.chown,2,uid,gid);}
void UnixNativeDispatcher_lchown0(JNIEnv* env,jclass,jlong address,jint uid,jint gid) {path_call(env,address,ids.chown,2,uid,gid);}
void UnixNativeDispatcher_chmod0(JNIEnv* env,jclass,jlong address,jint mode) {path_call(env,address,ids.chmod,1,mode);}
void UnixNativeDispatcher_fchown(JNIEnv* env,jclass,jint fd,jint,jint) {auto stat=fstat_descriptor(env,fd);if(stat)env->DeleteLocalRef(stat);}
void UnixNativeDispatcher_fchmod(JNIEnv* env,jclass,jint fd,jint mode) {
    if(mode&~07777){throw_unix(env,kEINVAL);return;}
    auto stat=fstat_descriptor(env,fd);if(stat)env->DeleteLocalRef(stat);
}
// utimes (microseconds): the modification time, through java.io.File's
// setLastModified (file_system.cpp); Windows keeps the access time itself.
void UnixNativeDispatcher_utimes0(JNIEnv* env,jclass,jlong address,jlong,jlong modified) {
    if(modified<0){throw_unix(env,kEINVAL);return;}
    auto stat=stat_name(env,address,ids.stat);if(!stat)return;
    env->DeleteLocalRef(stat);
    auto path=name(env,address);if(!path)return;
    auto file=env->NewObject(ids.file,ids.file_init,path);env->DeleteLocalRef(path);if(!file)return;
    const bool set=env->CallBooleanMethod(file,ids.file_set_modified,modified/1000);env->DeleteLocalRef(file);
    if(env->ExceptionCheck())return;
    if(!set)throw_unix(env,kEACCES);
}
// Directory streams: the names java.io.File.list gives (file_system.cpp:
// the disk directory itself, no "." or ".."), read one by one. A stream is a
// host ID, never a pointer, as owned descriptors are.
struct Directory {jobjectArray names=nullptr;jsize next=0,count=0;};
std::mutex directory_lock;
std::unordered_map<jlong,std::shared_ptr<Directory>> directories;
jlong next_directory=1;
constexpr size_t kMaximumDirectories=256;
jlong UnixNativeDispatcher_opendir0(JNIEnv* env,jclass,jlong address) {
    auto stat=stat_name(env,address,ids.stat);if(!stat)return 0;
    const jint mode=env->GetIntField(stat,ids.st_mode);env->DeleteLocalRef(stat);
    if((mode&kS_IFMT)!=kS_IFDIR){throw_unix(env,kENOTDIR);return 0;}
    auto path=name(env,address);if(!path)return 0;
    auto file=env->NewObject(ids.file,ids.file_init,path);env->DeleteLocalRef(path);if(!file)return 0;
    auto names=static_cast<jobjectArray>(env->CallObjectMethod(file,ids.file_list));env->DeleteLocalRef(file);
    if(env->ExceptionCheck())return 0;
    if(!names){throw_unix(env,kEACCES);return 0;}
    auto directory=std::make_shared<Directory>();
    directory->count=env->GetArrayLength(names);
    directory->names=static_cast<jobjectArray>(env->NewGlobalRef(names));env->DeleteLocalRef(names);
    if(!directory->names)return 0;
    jlong id=0;
    {std::lock_guard<std::mutex> guard(directory_lock);
        if(directories.size()<kMaximumDirectories){id=next_directory++;directories.emplace(id,directory);}}
    if(!id){env->DeleteGlobalRef(directory->names);throw_unix(env,kEMFILE);return 0;}
    return id;
}
std::shared_ptr<Directory> find_directory(jlong id) {
    std::lock_guard<std::mutex> guard(directory_lock);
    auto found=directories.find(id);return found==directories.end()?nullptr:found->second;
}
void UnixNativeDispatcher_closedir(JNIEnv* env,jclass,jlong id) {
    std::shared_ptr<Directory> directory;
    {std::lock_guard<std::mutex> guard(directory_lock);
        auto found=directories.find(id);if(found!=directories.end()){directory=found->second;directories.erase(found);}}
    if(!directory){throw_unix(env,kEBADF);return;}
    env->DeleteGlobalRef(directory->names);directory->names=nullptr;
}
jbyteArray UnixNativeDispatcher_readdir(JNIEnv* env,jclass,jlong id) {
    auto directory=find_directory(id);
    if(!directory){throw_unix(env,kEBADF);return nullptr;}
    jstring entry=nullptr;
    {std::lock_guard<std::mutex> guard(directory_lock);
        if(!directory->names || directory->next>=directory->count)return nullptr;
        entry=static_cast<jstring>(env->GetObjectArrayElement(directory->names,directory->next++));}
    auto result=utf8(env,entry);env->DeleteLocalRef(entry);return result;
}
// read/write of a descriptor ID into native memory, through Os.read/Os.write.
jint transfer_bytes(JNIEnv* env,jint fd,jlong address,jint count,bool writing) {
    if(count<0){throw_unix(env,kEINVAL);return -1;}
    if(!count)return 0;
    if(count>65536)count=65536;
    auto buffer=env->NewByteArray(count);if(!buffer)return -1;
    if(writing)env->SetByteArrayRegion(buffer,0,count,reinterpret_cast<const jbyte*>(address));
    auto object=descriptor(env,fd);if(!object){env->DeleteLocalRef(buffer);return -1;}
    auto self=os(env);
    const jint done=env->CallIntMethod(self,writing?ids.write:ids.read,object,buffer,0,count);
    env->DeleteLocalRef(self);env->DeleteLocalRef(object);
    if(failed(env)){env->DeleteLocalRef(buffer);return -1;}
    if(!writing && done>0)env->GetByteArrayRegion(buffer,0,done,reinterpret_cast<jbyte*>(address));
    env->DeleteLocalRef(buffer);return done<0?0:done;
}
jint UnixNativeDispatcher_read(JNIEnv* env,jclass,jint fd,jlong address,jint count) {return transfer_bytes(env,fd,address,count,false);}
jint UnixNativeDispatcher_write(JNIEnv* env,jclass,jint fd,jlong address,jint count) {return transfer_bytes(env,fd,address,count,true);}
void UnixNativeDispatcher_access0(JNIEnv* env,jclass,jlong address,jint mode) {
    auto path=name(env,address);if(!path)return;
    auto self=os(env);env->CallBooleanMethod(self,ids.access,path,mode);
    env->DeleteLocalRef(self);env->DeleteLocalRef(path);failed(env);
}
jboolean UnixNativeDispatcher_exists0(JNIEnv* env,jclass,jlong address) {
    auto path=name(env,address);if(!path){env->ExceptionClear();return JNI_FALSE;}
    auto self=os(env);const bool found=env->CallBooleanMethod(self,ids.access,path,kF_OK);
    env->DeleteLocalRef(self);env->DeleteLocalRef(path);
    if(env->ExceptionCheck()){env->ExceptionClear();return JNI_FALSE;}
    return found?JNI_TRUE:JNI_FALSE;
}
jbyteArray UnixNativeDispatcher_getpwuid(JNIEnv* env,jclass,jint uid) {
    auto self=os(env);auto passwd=env->CallObjectMethod(self,ids.getpwuid,uid);env->DeleteLocalRef(self);
    if(failed(env))return nullptr;
    if(!passwd){throw_unix(env,kENOENT);return nullptr;}
    auto user=static_cast<jstring>(env->GetObjectField(passwd,ids.pw_name));env->DeleteLocalRef(passwd);
    if(!user){throw_unix(env,kENOENT);return nullptr;}
    auto result=utf8(env,user);env->DeleteLocalRef(user);return result;
}
// The guest has no group database: no group is found (ENOENT, as getgrgid
// with no entry), and no name maps to an ID (-1, as the original).
jbyteArray UnixNativeDispatcher_getgrgid(JNIEnv* env,jclass,jint) {throw_unix(env,kENOENT);return nullptr;}
jint UnixNativeDispatcher_getpwnam0(JNIEnv*,jclass,jlong) {return -1;}
jint UnixNativeDispatcher_getgrnam0(JNIEnv*,jclass,jlong) {return -1;}
void UnixNativeDispatcher_statvfs0(JNIEnv* env,jclass,jlong address,jobject attrs) {
    auto path=name(env,address);if(!path)return;
    auto self=os(env);auto vfs=env->CallObjectMethod(self,ids.statvfs,path);
    env->DeleteLocalRef(self);env->DeleteLocalRef(path);
    if(failed(env))return;
    env->SetLongField(attrs,ids.s_frsize,env->GetLongField(vfs,ids.f_frsize));
    env->SetLongField(attrs,ids.s_blocks,env->GetLongField(vfs,ids.f_blocks));
    env->SetLongField(attrs,ids.s_bfree,env->GetLongField(vfs,ids.f_bfree));
    env->SetLongField(attrs,ids.s_bavail,env->GetLongField(vfs,ids.f_bavail));
    env->DeleteLocalRef(vfs);
}
// _PC_NAME_MAX (3) and _PC_PATH_MAX (4), as java.io's getNameMax0 answers.
jlong path_limit(JNIEnv* env,jint limit) {
    if(limit==3)return 255;
    if(limit==4)return 4096;
    throw_unix(env,kEINVAL);return -1;
}
jlong UnixNativeDispatcher_pathconf0(JNIEnv* env,jclass,jlong address,jint limit) {
    auto stat=stat_name(env,address,ids.stat);if(!stat)return -1;
    env->DeleteLocalRef(stat);return path_limit(env,limit);
}
jlong UnixNativeDispatcher_fpathconf(JNIEnv* env,jclass,jint fd,jint limit) {
    auto stat=fstat_descriptor(env,fd);if(!stat)return -1;
    env->DeleteLocalRef(stat);return path_limit(env,limit);
}
jbyteArray UnixNativeDispatcher_strerror(JNIEnv* env,jclass,jint code) {
    if(!ready)return env->NewByteArray(0);
    auto self=os(env);auto text=static_cast<jstring>(env->CallObjectMethod(self,ids.strerror,code));env->DeleteLocalRef(self);
    if(env->ExceptionCheck() || !text){env->ExceptionClear();return env->NewByteArray(0);}
    auto result=utf8(env,text);env->DeleteLocalRef(text);return result;
}
// UnixCopyFile.transfer: copies src to dst through the owned descriptors,
// stopping with ECANCELED when the int at the cancel address is set.
void UnixCopyFile_transfer(JNIEnv* env,jclass,jint dst,jint src,jlong cancel) {
    alignas(8) unsigned char buffer[8192];
    for(;;) {
        if(cancel && *reinterpret_cast<volatile jint*>(cancel)!=0){throw_unix(env,kECANCELED);return;}
        const jint count=transfer_bytes(env,src,reinterpret_cast<jlong>(buffer),sizeof(buffer),false);
        if(env->ExceptionCheck())return;
        if(count<=0)return;
        for(jint written=0;written<count;) {
            const jint done=transfer_bytes(env,dst,reinterpret_cast<jlong>(buffer+written),count-written,true);
            if(env->ExceptionCheck())return;
            if(done<=0){throw_unix(env,kEIO);return;}
            written+=done;
        }
    }
}
// LinuxNativeDispatcher: the guest has no mount table to read (setmntent
// fails, so LinuxFileSystem lists no file stores) and extended attributes are
// not offered, as Os.getxattr/setxattr answer (ENOTSUP).
void LinuxNativeDispatcher_init(JNIEnv* env,jclass) {
    if(!resolve(env) && !env->ExceptionCheck())jniThrowException(env,"java/lang/LinkageError","LinuxNativeDispatcher host natives");
}
jlong LinuxNativeDispatcher_setmntent0(JNIEnv* env,jclass,jlong,jlong) {throw_unix(env,kENOENT);return 0;}
jint LinuxNativeDispatcher_getmntent(JNIEnv* env,jclass,jlong,jobject) {throw_unix(env,kEBADF);return -1;}
void LinuxNativeDispatcher_endmntent(JNIEnv* env,jclass,jlong) {throw_unix(env,kEBADF);}
jint LinuxNativeDispatcher_fgetxattr0(JNIEnv* env,jclass,jint,jlong,jlong,jint) {throw_unix(env,kENOTSUP);return -1;}
void LinuxNativeDispatcher_fsetxattr0(JNIEnv* env,jclass,jint,jlong,jlong,jint) {throw_unix(env,kENOTSUP);}
void LinuxNativeDispatcher_fremovexattr0(JNIEnv* env,jclass,jint,jlong) {throw_unix(env,kENOTSUP);}
jint LinuxNativeDispatcher_flistxattr(JNIEnv* env,jclass,jint,jlong,jint) {throw_unix(env,kENOTSUP);return -1;}

#define ATTRS "Lsun/nio/fs/UnixFileAttributes;"
JNINativeMethod dispatcher_methods[]={
    NATIVE_METHOD(UnixNativeDispatcher,init,"()I"),
    NATIVE_METHOD(UnixNativeDispatcher,getcwd,"()[B"),
    NATIVE_METHOD(UnixNativeDispatcher,open0,"(JII)I"),
    NATIVE_METHOD(UnixNativeDispatcher,close,"(I)V"),
    NATIVE_METHOD(UnixNativeDispatcher,link0,"(JJ)V"),
    NATIVE_METHOD(UnixNativeDispatcher,unlink0,"(J)V"),
    NATIVE_METHOD(UnixNativeDispatcher,rename0,"(JJ)V"),
    NATIVE_METHOD(UnixNativeDispatcher,mkdir0,"(JI)V"),
    NATIVE_METHOD(UnixNativeDispatcher,rmdir0,"(J)V"),
    NATIVE_METHOD(UnixNativeDispatcher,readlink0,"(J)[B"),
    NATIVE_METHOD(UnixNativeDispatcher,realpath0,"(J)[B"),
    NATIVE_METHOD(UnixNativeDispatcher,symlink0,"(JJ)V"),
    NATIVE_METHOD(UnixNativeDispatcher,stat0,"(J" ATTRS ")V"),
    NATIVE_METHOD(UnixNativeDispatcher,stat1,"(J)I"),
    NATIVE_METHOD(UnixNativeDispatcher,lstat0,"(J" ATTRS ")V"),
    NATIVE_METHOD(UnixNativeDispatcher,fstat,"(I" ATTRS ")V"),
    NATIVE_METHOD(UnixNativeDispatcher,chown0,"(JII)V"),
    NATIVE_METHOD(UnixNativeDispatcher,lchown0,"(JII)V"),
    NATIVE_METHOD(UnixNativeDispatcher,fchown,"(III)V"),
    NATIVE_METHOD(UnixNativeDispatcher,chmod0,"(JI)V"),
    NATIVE_METHOD(UnixNativeDispatcher,fchmod,"(II)V"),
    NATIVE_METHOD(UnixNativeDispatcher,utimes0,"(JJJ)V"),
    NATIVE_METHOD(UnixNativeDispatcher,opendir0,"(J)J"),
    NATIVE_METHOD(UnixNativeDispatcher,closedir,"(J)V"),
    NATIVE_METHOD(UnixNativeDispatcher,readdir,"(J)[B"),
    NATIVE_METHOD(UnixNativeDispatcher,read,"(IJI)I"),
    NATIVE_METHOD(UnixNativeDispatcher,write,"(IJI)I"),
    NATIVE_METHOD(UnixNativeDispatcher,access0,"(JI)V"),
    NATIVE_METHOD(UnixNativeDispatcher,exists0,"(J)Z"),
    NATIVE_METHOD(UnixNativeDispatcher,getpwuid,"(I)[B"),
    NATIVE_METHOD(UnixNativeDispatcher,getgrgid,"(I)[B"),
    NATIVE_METHOD(UnixNativeDispatcher,getpwnam0,"(J)I"),
    NATIVE_METHOD(UnixNativeDispatcher,getgrnam0,"(J)I"),
    NATIVE_METHOD(UnixNativeDispatcher,statvfs0,"(JLsun/nio/fs/UnixFileStoreAttributes;)V"),
    NATIVE_METHOD(UnixNativeDispatcher,pathconf0,"(JI)J"),
    NATIVE_METHOD(UnixNativeDispatcher,fpathconf,"(II)J"),
    NATIVE_METHOD(UnixNativeDispatcher,strerror,"(I)[B")
};
#undef ATTRS
JNINativeMethod linux_methods[]={
    NATIVE_METHOD(LinuxNativeDispatcher,init,"()V"),
    NATIVE_METHOD(LinuxNativeDispatcher,setmntent0,"(JJ)J"),
    NATIVE_METHOD(LinuxNativeDispatcher,getmntent,"(JLsun/nio/fs/UnixMountEntry;)I"),
    NATIVE_METHOD(LinuxNativeDispatcher,endmntent,"(J)V"),
    NATIVE_METHOD(LinuxNativeDispatcher,fgetxattr0,"(IJJI)I"),
    NATIVE_METHOD(LinuxNativeDispatcher,fsetxattr0,"(IJJI)V"),
    NATIVE_METHOD(LinuxNativeDispatcher,fremovexattr0,"(IJ)V"),
    NATIVE_METHOD(LinuxNativeDispatcher,flistxattr,"(IJI)I")
};
JNINativeMethod copy_methods[]={NATIVE_METHOD(UnixCopyFile,transfer,"(IIJ)V")};
}
// Called from register_java_io_UnixFileSystem (file_system.cpp).
void AndroDosRegisterUnixDispatcher(JNIEnv* env) {
    jniRegisterNativeMethods(env,"sun/nio/fs/UnixNativeDispatcher",dispatcher_methods,NELEM(dispatcher_methods));
    jniRegisterNativeMethods(env,"sun/nio/fs/LinuxNativeDispatcher",linux_methods,NELEM(linux_methods));
    jniRegisterNativeMethods(env,"sun/nio/fs/UnixCopyFile",copy_methods,NELEM(copy_methods));
}
