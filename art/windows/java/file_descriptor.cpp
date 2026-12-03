// This bootstrap profile exposes only inherited standard CRT descriptors.
// Files/sockets are deliberately not admitted through this registration yet.
#include <jni.h>
#include <nativehelper/JNIHelp.h>
#include <nativehelper/jni_macros.h>
#include <cstdio>
#include <cstdlib>
#include <io.h>
namespace {
jfieldID descriptor;
void require_standard(jint fd) {
    if(fd<0 || fd>2 || _get_osfhandle(fd)==-1) {
        std::fputs("Windows libcore: descriptor is outside the standard-stream bootstrap profile\n",stderr);
        std::abort();
    }
}
jboolean FileDescriptor_getAppend(jint fd) {
    require_standard(fd);
    // The engine admits NUL and explicitly inherited pipes, never append files.
    return JNI_FALSE;
}
jboolean FileDescriptor_isSocket(jint fd) {require_standard(fd);return JNI_FALSE;}
void FileDescriptor_sync(JNIEnv* env,jobject object) {
    int fd=env->GetIntField(object,descriptor);require_standard(fd);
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
