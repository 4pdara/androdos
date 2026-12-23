// Real original JNI and signed Java image decoders; CPU/software allocation.
#include <jni.h>
#include <cstdio>
int register_android_graphics_BitmapFactory(JNIEnv*);
int register_android_graphics_ImageDecoder(JNIEnv*);
int register_android_graphics_NinePatch(JNIEnv*);
int register_android_graphics_ByteBufferStreamAdaptor(JNIEnv*);
bool AndroDosRegisterImages(JNIEnv* env) {
    return register_android_graphics_ImageDecoder(env)==JNI_OK && !env->ExceptionCheck()
        && register_android_graphics_NinePatch(env)==JNI_OK && !env->ExceptionCheck()
        && register_android_graphics_ByteBufferStreamAdaptor(env)>=0 && !env->ExceptionCheck()  // returns true; ImageDecoder of a read-only heap ByteBuffer
        && register_android_graphics_BitmapFactory(env)==JNI_OK && !env->ExceptionCheck();
}
bool AndroDosCheckImages(JNIEnv* env,jbyteArray encoded,jint red,jint blue) {
    auto type=env->FindClass("com/androdos/resourcefixture/ImageProbe");if(!type)return false;
    auto method=env->GetStaticMethodID(type,"run","([BII)V");if(!method)return false;
    jvalue args[3]{};args[0].l=encoded;args[1].i=red;args[2].i=blue;
    env->CallStaticVoidMethodA(type,method,args);env->DeleteLocalRef(type);
    if(env->ExceptionCheck())return false;
    std::fputs("ANDRODOS_FRAMEWORK_GRAPHICS=signed-Java-BitmapFactory-ImageDecoder-all-pixels-bounds-sampling-and-rejections\n",stderr);std::fflush(stderr);
    return true;
}
