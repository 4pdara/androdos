// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libmedia_jni.so (art/framework/MEDIA-HOST.md, milestone 2). android.media
// classes call System.loadLibrary("media_jni"); the engine's loader resolves
// that to this file beside the engine. The media code itself lives in the
// resource provider (AndroDosFrameworkResources.dll), with the host audio
// server it plays through; this library only forwards JNI_OnLoad to it, so
// the process has one copy of the media framework.
#include <windows.h>
#include <jni.h>

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    HMODULE resources = GetModuleHandleW(L"AndroDosFrameworkResources.dll");
    if (!resources) return JNI_ERR;
    auto onload = reinterpret_cast<jint (*)(JavaVM*)>(GetProcAddress(resources, "AndroDosMediaJniOnLoad"));
    return onload ? onload(vm) : JNI_ERR;
}
