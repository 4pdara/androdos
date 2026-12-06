// Classification queries never interpret guest integers as CRT handles. The
// profile supports inherited standard pipes/NUL and owned read-only disk files;
// none are sockets or append files. Actual I/O validates the owning backend.
#include <jni.h>
#include <nativehelper/JNIHelp.h>
#include <nativehelper/jni_macros.h>
#include <cstdio>
#include <cstdlib>
#include <io.h>
void AndroDosOwnedSync(JNIEnv*,jobject);
namespace {
jfieldID descriptor;
jboolean FileDescriptor_getAppend(jint) {return JNI_FALSE;}
// AOSP's getsockopt-based isSocket also returns false for invalid descriptors.
// This classification is not a descriptor validity or access authorization.
jboolean FileDescriptor_isSocket(jint) {return JNI_FALSE;}
void FileDescriptor_sync(JNIEnv* env,jobject object) {
    int fd=env->GetIntField(object,descriptor);
    // Owned files (descriptors from 64): flush their Windows handle.
    if(fd>2){AndroDosOwnedSync(env,object);if(env->ExceptionCheck()){env->ExceptionClear();jniThrowException(env,"java/io/SyncFailedException","Owned file sync failed");}return;}
    if(fd<0 || _get_osfhandle(fd)==-1) {
        jniThrowException(env,"java/io/SyncFailedException","Sync is unavailable for the read-only owned-file profile");return;
    }
    if(_commit(fd)!=0)jniThrowException(env,"java/io/SyncFailedException","Windows CRT commit failed");
}
JNINativeMethod methods[]={
    NATIVE_METHOD(FileDescriptor,sync,"()V"),
    CRITICAL_NATIVE_METHOD(FileDescriptor,isSocket,"(I)Z"),
    CRITICAL_NATIVE_METHOD(FileDescriptor,getAppend,"(I)Z")
};
}
extern "C" void register_java_io_FileDescriptor(JNIEnv* env) {
    jniRegisterNativeMethods(env,"java/io/FileDescriptor",methods,NELEM(methods));
    auto type=env->FindClass("java/io/FileDescriptor");
    if(type){descriptor=env->GetFieldID(type,"descriptor","I");env->DeleteLocalRef(type);}
}
