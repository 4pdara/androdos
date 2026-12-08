// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libmedia_jni.so and libsoundpool.so (art/framework/MEDIA-HOST.md,
// milestone 2). android.media classes call System.loadLibrary("media_jni"),
// SoundPool System.loadLibrary("soundpool"); the engine's loader resolves
// those to these files beside the engine. The media code itself lives in the
// resource provider (AndroDosFrameworkResources.dll), with the host audio
// server it plays through; each library only forwards JNI_OnLoad to its entry
// there (ANDRODOS_MEDIA_ENTRY), so the process has one copy of the media
// framework.
#include <windows.h>
#include <jni.h>

#ifndef ANDRODOS_MEDIA_ENTRY
#define ANDRODOS_MEDIA_ENTRY "AndroDosMediaJniOnLoad"
#endif

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    HMODULE resources = GetModuleHandleW(L"AndroDosFrameworkResources.dll");
    if (!resources) return JNI_ERR;
    auto onload = reinterpret_cast<jint (*)(JavaVM*)>(GetProcAddress(resources, ANDRODOS_MEDIA_ENTRY));
    return onload ? onload(vm) : JNI_ERR;
}
