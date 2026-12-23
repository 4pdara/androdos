// SPDX-License-Identifier: Apache-2.0
// libinner.so: the native methods of AsAndroid, found through libouter.so, which needs this library.
#include <jni.h>
#include <time.h>
#include <stdlib.h>

int inner_value(int value) { return value + 1; }

JNIEXPORT jint JNICALL Java_com_androdos_appsfixture_AsAndroid_inner(JNIEnv* env, jclass type, jint value) {
    (void)env; (void)type;
    return inner_value(value);
}
JNIEXPORT jint JNICALL Java_com_androdos_appsfixture_AsAndroid_offset(JNIEnv* env, jclass type, jlong seconds) {
    (void)env; (void)type;
    const time_t at = (time_t)seconds;
    struct tm local;
    return localtime_r(&at, &local) ? (jint)local.tm_gmtoff : -1;
}
