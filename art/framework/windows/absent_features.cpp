// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Public Android classes over a device feature or service that is not here
// (DRM plug-ins, RenderScript drivers, USB host, tuners ...). Without natives
// an app that only asks whether the feature exists ends with
// UnsatisfiedLinkError, which no SDK catches; with these it gets the answer of
// a device without the feature. Natives that only an object this file never
// lets anyone create could call stay absent, and are listed with that reason in
// art/framework/natives-allowed.json. Nothing here says that a protection
// exists: there is no DRM scheme, and no certificate of any kind.
#include <jni.h>
#include <nativehelper/JNIHelp.h>
#include <nativehelper/ScopedLocalRef.h>
#include <nativehelper/ScopedUtfChars.h>
#include <atomic>
#include <cstdio>
#include "absent_natives.h"

namespace {
// ---- android.media.MediaDrm, MediaCrypto: no DRM plug-in.
// getSupportedCryptoSchemesNative: 16 bytes for each scheme.
jbyteArray no_schemes(JNIEnv* env, jobject) { return env->NewByteArray(0); }
jboolean scheme_supported(JNIEnv* env, jobject, jbyteArray uuid) {
    if (!uuid || env->GetArrayLength(uuid) != 16) jniThrowException(env, "java/lang/IllegalArgumentException", nullptr);
    return JNI_FALSE;
}
jboolean drm_scheme_supported(JNIEnv* env, jobject self, jbyteArray uuid, jstring, jint) { return scheme_supported(env, self, uuid); }
const JNINativeMethod drm[] = {
    ADR_ANSWER("native_init", "()V", 0),
    ADR_ANSWER("native_release", "()V", 0),  // close() and finalize() of an object whose constructor threw
    ADR_THROW("native_setup", "(Ljava/lang/Object;[BLjava/lang/String;)V", "android/media/UnsupportedSchemeException", "Failed to instantiate drm object."),
    MAKE_JNI_NATIVE_METHOD("getSupportedCryptoSchemesNative", "()[B", no_schemes),
    MAKE_JNI_NATIVE_METHOD("isCryptoSchemeSupportedNative", "([BLjava/lang/String;I)Z", drm_scheme_supported),
};
void crypto_setup(JNIEnv* env, jobject self, jbyteArray uuid, jbyteArray) {
    scheme_supported(env, self, uuid);
    if (!env->ExceptionCheck()) jniThrowException(env, "android/media/MediaCryptoException", "Failed to instantiate crypto object: crypto not available");
}
const JNINativeMethod crypto[] = {
    ADR_ANSWER("native_init", "()V", 0),
    ADR_ANSWER("native_finalize", "()V", 0),
    ADR_ANSWER("release", "()V", 0),
    MAKE_JNI_NATIVE_METHOD("native_setup", "([B[B)V", crypto_setup),
    MAKE_JNI_NATIVE_METHOD("isCryptoSchemeSupportedNative", "([B)Z", scheme_supported),
};
// MediaDescrambler: MediaCas finds no CAS service, so the constructor throws UnsupportedCasException.
const JNINativeMethod descrambler[] = {ADR_ANSWER("native_init", "()V", 0), ADR_ANSWER("native_release", "()V", 0)};

// ---- android.drm.DrmManagerClient: a DRM service with no plug-in
// (frameworks/av drm/drmserver DrmManager.cpp: the result each call starts with).
constexpr jint kDrmUnknown = -2000;  // DrmManagerClient.ERROR_UNKNOWN
jint drm_client(JNIEnv*, jobject) { static std::atomic<jint> last{0x1000}; return ++last; }
jstring drm_mime_type(JNIEnv* env, jobject, jint, jstring, jobject) { return env->NewStringUTF(""); }
jobjectArray drm_support(JNIEnv* env, jobject, jint) {
    ScopedLocalRef<jclass> type(env, env->FindClass("android/drm/DrmSupportInfo"));
    return type.get() ? env->NewObjectArray(0, type.get(), nullptr) : nullptr;
}
const JNINativeMethod drm_manager[] = {
    MAKE_JNI_NATIVE_METHOD("_initialize", "()I", drm_client),
    ADR_ANSWER("_setListeners", "(ILjava/lang/Object;)V", 0),
    ADR_ANSWER("_release", "(I)V", 0),
    ADR_ANSWER("_installDrmEngine", "(ILjava/lang/String;)V", 0),
    ADR_ANSWER("_getConstraints", "(ILjava/lang/String;I)Landroid/content/ContentValues;", 0),
    ADR_ANSWER("_getMetadata", "(ILjava/lang/String;)Landroid/content/ContentValues;", 0),
    ADR_ANSWER("_canHandle", "(ILjava/lang/String;Ljava/lang/String;)Z", JNI_FALSE),
    ADR_ANSWER("_processDrmInfo", "(ILandroid/drm/DrmInfo;)Landroid/drm/DrmInfoStatus;", 0),
    ADR_ANSWER("_acquireDrmInfo", "(ILandroid/drm/DrmInfoRequest;)Landroid/drm/DrmInfo;", 0),
    ADR_ANSWER("_saveRights", "(ILandroid/drm/DrmRights;Ljava/lang/String;Ljava/lang/String;)I", kDrmUnknown),
    ADR_ANSWER("_getDrmObjectType", "(ILjava/lang/String;Ljava/lang/String;)I", 0),  // DrmObjectType.UNKNOWN
    MAKE_JNI_NATIVE_METHOD("_getOriginalMimeType", "(ILjava/lang/String;Ljava/io/FileDescriptor;)Ljava/lang/String;", drm_mime_type),
    ADR_ANSWER("_checkRightsStatus", "(ILjava/lang/String;I)I", 1),  // RightsStatus.RIGHTS_INVALID
    ADR_ANSWER("_removeRights", "(ILjava/lang/String;)I", kDrmUnknown),
    ADR_ANSWER("_removeAllRights", "(I)I", kDrmUnknown),
    ADR_ANSWER("_openConvertSession", "(ILjava/lang/String;)I", -1),
    ADR_ANSWER("_convertData", "(II[B)Landroid/drm/DrmConvertedStatus;", 0),
    ADR_ANSWER("_closeConvertSession", "(II)Landroid/drm/DrmConvertedStatus;", 0),
    MAKE_JNI_NATIVE_METHOD("_getAllSupportInfo", "(I)[Landroid/drm/DrmSupportInfo;", drm_support),
};

// ---- android.renderscript: no driver. RenderScript.create throws
// RSDriverException, an RSRuntimeException, which image libraries catch to use
// their own code; without _nInit the class itself could not be initialized.
const JNINativeMethod render_script[] = {
    ADR_ANSWER("_nInit", "()V", 0),
    ADR_ANSWER("rsnSystemGetPointerSize", "()I", 8),
    ADR_ANSWER("nDeviceCreate", "()J", 0),
    ADR_ANSWER("rsnContextCreate", "(JIII)J", 0),
    ADR_ANSWER("rsnContextCreateGL", "(JIIIIIIIIIIIIFI)J", 0),
};

// ---- android.media: no JET (SONiVOX) player; every call answers false, as after a failed setup.
const JNINativeMethod jet_player[] = {
    ADR_ANSWER("native_setup", "(Ljava/lang/Object;II)Z", JNI_FALSE),
    ADR_ANSWER("native_finalize", "()V", 0),
    ADR_ANSWER("native_release", "()V", 0),
    ADR_ANSWER("native_loadJetFromFile", "(Ljava/lang/String;)Z", JNI_FALSE),
    ADR_ANSWER("native_loadJetFromFileD", "(Ljava/io/FileDescriptor;JJ)Z", JNI_FALSE),
    ADR_ANSWER("native_closeJetFile", "()Z", JNI_FALSE),
    ADR_ANSWER("native_playJet", "()Z", JNI_FALSE),
    ADR_ANSWER("native_pauseJet", "()Z", JNI_FALSE),
    ADR_ANSWER("native_queueJetSegment", "(IIIIIB)Z", JNI_FALSE),
    ADR_ANSWER("native_queueJetSegmentMuteArray", "(IIII[ZB)Z", JNI_FALSE),
    ADR_ANSWER("native_setMuteFlags", "(IZ)Z", JNI_FALSE),
    ADR_ANSWER("native_setMuteArray", "([ZZ)Z", JNI_FALSE),
    ADR_ANSWER("native_setMuteFlag", "(IZZ)Z", JNI_FALSE),
    ADR_ANSWER("native_triggerClip", "(I)Z", JNI_FALSE),
    ADR_ANSWER("native_clearQueue", "()Z", JNI_FALSE),
};
// MediaSync and ImageWriter need a producer of a Surface's buffers that takes
// them from the processor; the surfaces here have none.
const JNINativeMethod media_sync[] = {
    ADR_ANSWER("native_init", "()V", 0),
    ADR_THROW("native_setup", "()V", "java/lang/UnsupportedOperationException", "MediaSync is not available on this device"),
    ADR_ANSWER("native_finalize", "()V", 0),
    ADR_ANSWER("native_release", "()V", 0),
};
const JNINativeMethod image_writer[] = {
    ADR_ANSWER("nativeClassInit", "()V", 0),
    ADR_THROW("nativeInit", "(Ljava/lang/Object;Landroid/view/Surface;IIIZIIJ)J", "java/lang/UnsupportedOperationException", "ImageWriter is not available on this device"),
};
// MediaParser's report to the metrics service, which is not here.
const JNINativeMethod media_parser[] = {
    ADR_ANSWER("nativeSubmitMetrics", "(Ljava/lang/String;Ljava/lang/String;ZLjava/lang/String;Ljava/lang/String;JJLjava/lang/String;Ljava/lang/String;Ljava/lang/String;II)V", 0),
};

// ---- android.view.MotionPredictor: "prediction is not available" (the
// original without its model file, or for a device that has none).
void motion_free(void*) {}
jlong motion_finalizer(JNIEnv*, jobject) { return static_cast<jlong>(reinterpret_cast<uintptr_t>(&motion_free)); }
const JNINativeMethod motion_predictor[] = {
    ADR_ANSWER("nativeInitialize", "(I)J", 1),
    MAKE_JNI_NATIVE_METHOD("nativeGetNativeMotionPredictorFinalizer", "()J", motion_finalizer),
    ADR_ANSWER("nativeRecord", "(JLandroid/view/MotionEvent;)V", 0),
    ADR_ANSWER("nativePredict", "(JJ)Landroid/view/MotionEvent;", 0),
    ADR_ANSWER("nativeIsPredictionAvailable", "(JII)Z", JNI_FALSE),
};

// ---- Camera: no RAW picture is ever made, so there is none to write.
const JNINativeMethod dng_creator[] = {
    ADR_ANSWER("nativeClassInit", "()V", 0),
    ADR_THROW("nativeInit", "(Landroid/hardware/camera2/impl/CameraMetadataNative;Landroid/hardware/camera2/impl/CameraMetadataNative;Ljava/lang/String;)V",
              "java/lang/IllegalArgumentException", "The camera's characteristics have no RAW metadata"),
    ADR_ANSWER("nativeDestroy", "()V", 0),
};

// ---- android.hardware.usb.UsbDevice: the two static conversions (system/core
// libusbhost usbhost.c); there is no device to open.
jint usb_id(JNIEnv* env, jobject, jstring name) {
    ScopedUtfChars text(env, name);
    if (!text.c_str()) return 0;
    int bus = 0, device = 0;
    std::sscanf(text.c_str(), "/dev/bus/usb/%d/%d", &bus, &device);
    return bus * 1000 + device;
}
jstring usb_name(JNIEnv* env, jobject, jint id) {
    char text[64];
    std::snprintf(text, sizeof text, "/dev/bus/usb/%03d/%03d", static_cast<int>(id) / 1000, static_cast<int>(id) % 1000);
    return env->NewStringUTF(text);
}
const JNINativeMethod usb_device[] = {
    MAKE_JNI_NATIVE_METHOD("native_get_device_id", "(Ljava/lang/String;)I", usb_id),
    MAKE_JNI_NATIVE_METHOD("native_get_device_name", "(I)Ljava/lang/String;", usb_name),
};

// ---- System services an app may ask, and that nobody runs here.
// VpnService.protect: false when the app is not a prepared VPN.
const JNINativeMethod network_internal[] = {
    ADR_ANSWER("setAllowNetworkingForProcess", "(Z)V", 0),
    ADR_ANSWER("protectFromVpn", "(I)Z", JNI_FALSE),
    ADR_ANSWER("protectFromVpn", "(Ljava/io/FileDescriptor;)Z", JNI_FALSE),
};
// OverlayManager.commit and getOverlayInfosForTarget: no idmap2.
const JNINativeMethod overlay_manager[] = {
    ADR_THROW("createFrroFile", "(Ljava/lang/String;Landroid/os/FabricatedOverlayInternal;)V", "java/io/IOException", "Overlays are not available on this device"),
    ADR_THROW("createIdmapFile", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;ZZZZZZ)V", "java/io/IOException", "Overlays are not available on this device"),
    ADR_THROW("getFabricatedOverlayInfo", "(Ljava/lang/String;)Landroid/os/FabricatedOverlayInfo;", "java/io/IOException", "Overlays are not available on this device"),
};
// HIDL services (MediaCas asks for one): the hardware service manager knows none.
void hw_free(void*) {}
void hw_setup(JNIEnv* env, jobject binder) {  // HwBinder registers mNativeContext, which must not be 0
    ScopedLocalRef<jclass> type(env, env->FindClass("android/os/HwBinder"));
    const jfieldID context = type.get() ? env->GetFieldID(type.get(), "mNativeContext", "J") : nullptr;
    if (context) env->SetLongField(binder, context, 1);
}
jlong hw_init(JNIEnv*, jobject) { return static_cast<jlong>(reinterpret_cast<uintptr_t>(&hw_free)); }
const JNINativeMethod hw_binder[] = {
    MAKE_JNI_NATIVE_METHOD("native_init", "()J", hw_init),
    MAKE_JNI_NATIVE_METHOD("native_setup", "()V", hw_setup),
    ADR_THROW("getService", "(Ljava/lang/String;Ljava/lang/String;Z)Landroid/os/IHwBinder;", "java/util/NoSuchElementException", ""),
};

// media.metrics collects statistics for the system: taken and dropped.
const JNINativeMethod media_metrics[] = {
    ADR_ANSWER("native_submit_bytebuffer", "(Ljava/nio/ByteBuffer;I)I", 0),
};

template <size_t N> bool bind(JNIEnv* env, const char* name, const JNINativeMethod (&methods)[N]) {
    ScopedLocalRef<jclass> type(env, env->FindClass(name));
    const bool bound = type.get() && env->RegisterNatives(type.get(), methods, static_cast<jint>(N)) == JNI_OK && !env->ExceptionCheck();
    if (!bound) std::fprintf(stderr, "ANDRODOS_ABSENT_FEATURE_UNBOUND=%s\n", name);
    return bound;
}
}  // namespace

bool AndroDosRegisterAbsentFeatures(JNIEnv* env) {
    return bind(env, "android/media/MediaDrm", drm) && bind(env, "android/media/MediaCrypto", crypto) && bind(env, "android/media/MediaDescrambler", descrambler) &&
        bind(env, "android/drm/DrmManagerClient", drm_manager) && bind(env, "android/renderscript/RenderScript", render_script) &&
        bind(env, "android/media/JetPlayer", jet_player) && bind(env, "android/media/MediaSync", media_sync) && bind(env, "android/media/ImageWriter", image_writer) &&
        bind(env, "android/media/MediaParser", media_parser) && bind(env, "android/view/MotionPredictor", motion_predictor) &&
        bind(env, "android/hardware/camera2/DngCreator", dng_creator) && bind(env, "android/hardware/usb/UsbDevice", usb_device) &&
        bind(env, "com/android/internal/net/NetworkUtilsInternal", network_internal) && bind(env, "com/android/internal/content/om/OverlayManagerImpl", overlay_manager) &&
        bind(env, "android/os/HwBinder", hw_binder) && bind(env, "android/media/MediaMetrics", media_metrics);
}
