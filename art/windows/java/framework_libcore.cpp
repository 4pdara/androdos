// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Natives of java.base classes that public Java APIs reach and libcore's
// Windows build (owned_files.cpp, owned_sockets.cpp, unix_dispatcher.cpp) does
// not have: System.console(), java.util.prefs' lock files, and what
// asynchronous sockets, WatchService and Unix domain SocketChannels need to
// say, as their APIs document it, that they are not to be had here.
#include <jni.h>
#include "absent_natives.h"
#include <nativehelper/jni_macros.h>
#include <cstdint>
#include <string>

namespace adr_bionic{int64_t host_syscall(int64_t nr,int64_t a1,int64_t a2,int64_t a3,int64_t a4,int64_t a5,int64_t a6);}

namespace {
constexpr int64_t kClose=3,kFcntl=72,kOpenat=257,kFchmodat=268,kAtFdcwd=-100;
int64_t call(int64_t nr,int64_t a=0,int64_t b=0,int64_t c=0,int64_t d=0){return adr_bionic::host_syscall(nr,a,b,c,d,0,0);}
// FileSystemPreferences.c: an fcntl lock on the lock file. {descriptor, 0} or {0, errno}.
struct Flock {int16_t type,whence;int64_t start,length;int32_t pid;};
jintArray prefs_lock(JNIEnv* env,jclass,jstring name,jint permission,jboolean shared) {
    const char* path=name?env->GetStringUTFChars(name,nullptr):nullptr;if(!path)return nullptr;
    constexpr int kReadOnly=0,kReadWriteCreate=02|0100,kCloexec=02000000,kSetLock=6;
    int64_t fd=call(kOpenat,kAtFdcwd,reinterpret_cast<int64_t>(path),(shared?kReadOnly:kReadWriteCreate)|kCloexec,permission);
    env->ReleaseStringUTFChars(name,path);
    jint result[2]={0,0};
    if(fd<0)result[1]=static_cast<jint>(-fd);
    else {
        Flock lock{static_cast<int16_t>(shared?0:1),0,0,0,0};  // F_RDLCK, F_WRLCK; SEEK_SET, the whole file
        const int64_t error=call(kFcntl,fd,kSetLock,reinterpret_cast<int64_t>(&lock));
        if(error<0){result[1]=static_cast<jint>(-error);call(kClose,fd);}
        else result[0]=static_cast<jint>(fd);
    }
    auto array=env->NewIntArray(2);if(array)env->SetIntArrayRegion(array,0,2,result);
    return array;
}
jint prefs_unlock(JNIEnv*,jclass,jint fd){const int64_t error=call(kClose,fd);return error<0?static_cast<jint>(-error):0;}  // closing drops the lock
jint prefs_chmod(JNIEnv* env,jclass,jstring name,jint permission) {
    const char* path=name?env->GetStringUTFChars(name,nullptr):nullptr;if(!path)return 14;  // EFAULT
    const int64_t error=call(kFchmodat,kAtFdcwd,reinterpret_cast<int64_t>(path),permission);
    env->ReleaseStringUTFChars(name,path);return error<0?static_cast<jint>(-error):0;
}
JNINativeMethod preferences_methods[]={
    MAKE_JNI_NATIVE_METHOD("lockFile0","(Ljava/lang/String;IZ)[I",prefs_lock),
    MAKE_JNI_NATIVE_METHOD("unlockFile0","(I)I",prefs_unlock),
    MAKE_JNI_NATIVE_METHOD("chmod","(Ljava/lang/String;I)I",prefs_chmod),
};
// An app has no terminal: System.console() is null. Console's initializer asks for the
// encoding first; null is the default charset, as on a device.
JNINativeMethod console_methods[]={ADR_ANSWER("istty","()Z",JNI_FALSE),ADR_ANSWER("encoding","()Ljava/lang/String;",0)};
// AsynchronousSocketChannel.open and its like: no epoll over libcore's
// descriptors, so opening a channel group throws the IOException it may.
JNINativeMethod epoll_methods[]={
    ADR_ANSWER("eventSize","()I",12),
    ADR_ANSWER("eventsOffset","()I",0),
    ADR_ANSWER("dataOffset","()I",4),
    ADR_THROW("epollCreate","()I","java/io/IOException","Asynchronous sockets are not supported"),
};
JNINativeMethod server_channel_methods[]={ADR_ANSWER("initIDs","()V",0)};
// FileSystem.newWatchService throws an IOException, as without inotify.
JNINativeMethod watch_methods[]={
    ADR_ANSWER("eventSize","()I",16),
    ADR_THROW("inotifyInit","()I","sun/nio/fs/UnixException","File watching is not supported"),
};
jintArray watch_offsets(JNIEnv* env,jclass) {
    const jint offsets[5]={0,4,8,12,16};  // struct inotify_event: wd, mask, cookie, len, name
    auto array=env->NewIntArray(5);if(array)env->SetIntArrayRegion(array,0,5,offsets);
    return array;
}
JNINativeMethod watch_offset_methods[]={MAKE_JNI_NATIVE_METHOD("eventOffsets","()[I",watch_offsets)};
// SocketChannel.open(StandardProtocolFamily.UNIX): UnsupportedOperationException.
JNINativeMethod unix_domain_methods[]={ADR_ANSWER("init","()Z",JNI_FALSE)};
// bionic fdsan.cpp: android_fdsan_get_tag_type and _value.
jstring fdsan_type(JNIEnv* env,jobject,jlong tag) {
    static constexpr const char* names[]={"native object of unknown type","FILE*","DIR*","unique_fd","sqlite","FileInputStream","FileOutputStream",
        "RandomAccessFile","ParcelFileDescriptor","ART FdFile","DatagramSocketImpl","SocketImpl","ZipArchive","native_handle_t","Parcel"};
    const auto type=static_cast<uint64_t>(tag)>>56;
    return env->NewStringUTF(type==0xff?"native object of unknown type":type<sizeof names/sizeof names[0]?names[type]:"object of unknown type");
}
jlong fdsan_value(JNIEnv*,jobject,jlong tag) {  // the low 56 bits, sign-extended
    return static_cast<jlong>(static_cast<uint64_t>(tag)<<8)>>8;
}
JNINativeMethod fdsan_methods[]={
    MAKE_JNI_NATIVE_METHOD("android_fdsan_get_tag_type","(J)Ljava/lang/String;",fdsan_type),
    MAKE_JNI_NATIVE_METHOD("android_fdsan_get_tag_value","(J)J",fdsan_value),
};
template<size_t N> bool bind(JNIEnv* env,const char* name,const JNINativeMethod (&methods)[N]) {
    auto type=env->FindClass(name);if(!type)return false;
    const bool okay=env->RegisterNatives(type,methods,N)==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
}
bool AndroDosRegisterFrameworkLibcore(JNIEnv* env) {
    return bind(env,"java/util/prefs/FileSystemPreferences",preferences_methods) && bind(env,"java/io/Console",console_methods) &&
           bind(env,"sun/nio/ch/EPoll",epoll_methods) && bind(env,"sun/nio/ch/UnixAsynchronousServerSocketChannelImpl",server_channel_methods) &&
           bind(env,"sun/nio/fs/LinuxWatchService",watch_methods) && bind(env,"sun/nio/fs/LinuxWatchService",watch_offset_methods) &&
           bind(env,"sun/nio/ch/UnixDomainSockets",unix_domain_methods) && bind(env,"libcore/io/Linux",fdsan_methods);
}
