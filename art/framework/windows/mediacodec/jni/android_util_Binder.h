#pragma once
// core/jni's android_util_Binder.h for the media JNI: the Parcel access of
// the in-process bridge (art/framework/windows/sqlite) and the native IBinder
// of a Java Binder object. A Java Binder here (e.g. the IMediaHTTPService
// MediaExtractor.setDataSource passes for http URLs) has no native libbinder
// object behind it: ibinderForJavaObject gives none (mediacodec/jni/media_jni.cpp),
// and the media framework then reads local files and data sources only.
#include <jni.h>
#include <binder/IInterface.h>
#include "sqlite/android_os_Parcel.h"
namespace android {
sp<IBinder> ibinderForJavaObject(JNIEnv* env, jobject object);
}  // namespace android
