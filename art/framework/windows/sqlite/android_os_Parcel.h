// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): the native Parcel of a java Parcel (core/jni
// android_os_Parcel.h), over the engine's Parcel (sqlite/binder/Parcel.h).
#pragma once
#include <jni.h>
#include <binder/Parcel.h>

namespace android {
// Valid until the fourth next call on the same thread (MediaPlayer's invoke
// holds two); null for a null Parcel.
Parcel* parcelForJavaObject(JNIEnv* env, jobject obj);
// A new android.os.Parcel (Parcel.obtain()), as core/jni's; media JNI
// (MediaPlayer's event listener) only.
jobject createJavaParcelObject(JNIEnv* env);
}  // namespace android
