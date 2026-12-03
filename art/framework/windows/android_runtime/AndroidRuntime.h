#pragma once
#include <jni.h>

// Windows host-side entry used by the original Framework resource callbacks.
// This is not an Android system server, Activity implementation or test runner.
namespace android {
class AndroidRuntime {
public:
    static JNIEnv* getJNIEnv();
};
}
