// Run signed APK Java through original Matrix/RectF and original Skia JNI.
#include <jni.h>
#include <cstdio>
int register_android_graphics_Graphics(JNIEnv*);
namespace android {
int register_android_graphics_Matrix(JNIEnv*);
}
#if defined(ANDRODOS_JAVA_CANVAS)
bool AndroDosRegisterCanvas(JNIEnv*);
#endif
bool AndroDosRegisterGeometry(JNIEnv* env) {
#if defined(ANDRODOS_JAVA_CANVAS)
    if(!AndroDosRegisterCanvas(env))return false;
#endif
    return register_android_graphics_Graphics(env)==JNI_OK && !env->ExceptionCheck()
        && android::register_android_graphics_Matrix(env)==JNI_OK && !env->ExceptionCheck();
}
bool AndroDosCheckGeometry(JNIEnv* env) {
    auto type=env->FindClass("com/androdos/resourcefixture/GeometryProbe");if(!type)return false;
    auto method=env->GetStaticMethodID(type,"run","(FFFF)V");if(!method)return false;
    jvalue values[4]{};values[0].f=1.25f;values[1].f=2.5f;values[2].f=7;values[3].f=-3;
    env->CallStaticVoidMethodA(type,method,values);env->DeleteLocalRef(type);
    if(env->ExceptionCheck())return false;
    std::fputs("ANDRODOS_FRAMEWORK_GRAPHICS=original-Java-Matrix-transform-inverse-RectF-and-rejections\n",stderr);std::fflush(stderr);
    return true;
}
