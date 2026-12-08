// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libmediandk's two ties to its process, as this host has them
// (art/framework/MEDIA-HOST.md, milestone 2).
//
// AMediaExtractor_setDataSourceFd takes a native descriptor, a C runtime one
// here (SoundPool's Sound passes the duplicate it made). The original
// function (NdkMediaExtractor.cpp, compiled with the name below) is called
// with this thread's descriptors marked as the host's, so the duplicate
// NuMediaExtractor makes of it is a C runtime one (jni/guest_fd.cpp).
//
// NdkJavaVMHelper::getJNIEnv (NdkJavaVMHelper.cpp) asks JNI_GetCreatedJavaVMs
// for the process's VM; the media code here lives in the resource provider,
// which holds that VM already (AndroidRuntime::getJNIEnv, the same GetEnv).
#include <android_runtime/AndroidRuntime.h>
#include <media/NdkMediaExtractor.h>
#include "NdkJavaVMHelperPriv.h"

extern "C" void AndroDosMediaHostDescriptors(bool host);
extern "C" media_status_t AndroDosNdkExtractorSetDataSourceFd(AMediaExtractor* extractor, int fd, off64_t offset, off64_t length);

extern "C" media_status_t AMediaExtractor_setDataSourceFd(AMediaExtractor* extractor, int fd, off64_t offset, off64_t length) {
    struct Mark {
        Mark() { AndroDosMediaHostDescriptors(true); }
        ~Mark() { AndroDosMediaHostDescriptors(false); }
    } mark;
    return AndroDosNdkExtractorSetDataSourceFd(extractor, fd, offset, length);
}

namespace android {
JNIEnv* NdkJavaVMHelper::getJNIEnv() { return AndroidRuntime::getJNIEnv(); }
}  // namespace android
