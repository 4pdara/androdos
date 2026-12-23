// SPDX-License-Identifier: Apache-2.0
// The accounts fixture's native library: makes the token text, so that a
// token in the client proves that this library ran in the system app's process.
#include <jni.h>
#include <stdio.h>
#include <unistd.h>

JNIEXPORT jstring JNICALL Java_com_androdos_accountfixture_Tokens_make(JNIEnv* env, jclass type, jstring name, jint uid) {
    char text[256];
    (void)type;
    const char* bytes = (*env)->GetStringUTFChars(env, name, NULL);
    if (bytes == NULL) return NULL;
    snprintf(text, sizeof(text), "native-token:%s:%d:%d", bytes, (int)uid, (int)getuid());
    (*env)->ReleaseStringUTFChars(env, name, bytes);
    return (*env)->NewStringUTF(env, text);
}
