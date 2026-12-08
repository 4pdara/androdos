#pragma once
#include <jni.h>
#include <nativehelper/JNIHelp.h>

// Windows host-side entry used by the original Framework resource callbacks.
// This is not an Android system server, Activity implementation or test runner.
namespace android {
class AndroidRuntime {
public:
    static JNIEnv* getJNIEnv();
    // The registration the media JNI calls (AndroidRuntime.cpp: jniRegisterNativeMethods).
    static int registerNativeMethods(JNIEnv* env, const char* className, const JNINativeMethod* methods, int count) {
        return jniRegisterNativeMethods(env, className, methods, count);
    }
};
}
