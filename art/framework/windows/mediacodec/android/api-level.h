#pragma once
// bionic's <android/api-level.h> (which bionic's sys/cdefs.h includes for
// every unit on Android). The device API level is the one of the Framework
// this engine runs: Android 16 (36), what ro.build.version.sdk would say.
#define __ANDROID_API_FUTURE__ 10000
#define __ANDROID_API_G__ 9
#define __ANDROID_API_I__ 14
#define __ANDROID_API_J__ 16
#define __ANDROID_API_J_MR1__ 17
#define __ANDROID_API_J_MR2__ 18
#define __ANDROID_API_K__ 19
#define __ANDROID_API_L__ 21
#define __ANDROID_API_L_MR1__ 22
#define __ANDROID_API_M__ 23
#define __ANDROID_API_N__ 24
#define __ANDROID_API_N_MR1__ 25
#define __ANDROID_API_O__ 26
#define __ANDROID_API_O_MR1__ 27
#define __ANDROID_API_P__ 28
#define __ANDROID_API_Q__ 29
#define __ANDROID_API_R__ 30
#define __ANDROID_API_S__ 31
#define __ANDROID_API_T__ 33
#define __ANDROID_API_U__ 34
#define __ANDROID_API_V__ 35
#define __ANDROID_API_B__ 36
#define ANDRODOS_DEVICE_API_LEVEL 36
#ifdef __cplusplus
extern "C" {
#endif
static inline int android_get_device_api_level(void) { return ANDRODOS_DEVICE_API_LEVEL; }
static inline int android_get_application_target_sdk_version(void) { return ANDRODOS_DEVICE_API_LEVEL; }
#ifdef __cplusplus
}
#endif
