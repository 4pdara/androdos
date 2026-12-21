// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): android.hardware.Camera's natives (frameworks/base
// core/jni/android_hardware_Camera.cpp, registered by AndroidRuntime) for a
// device with no camera. The original JNI asks the camera service
// (libcamera_client: Camera::getNumberOfCameras, getCameraInfo, connect);
// AndroDos has no camera service and exposes no camera of the host, so every
// answer here is the original JNI's answer when that service reports no
// camera, line for line:
// - _getNumberOfCameras: the service's count, 0;
// - _getCameraInfo: any id is >= 0 cameras: RuntimeException "Unknown camera ID";
// - native_setup: Camera::connect returns no camera: -EACCES (Camera.java
//   throws "Fail to connect to camera service");
// - native_release and _addCallbackBuffer: no native context, nothing to do;
// - every other native reaches get_native_camera with no context: RuntimeException
//   "Camera is being used after Camera.release() was called" (a Camera object
//   never exists, its constructor throws).
// Open Camera called getNumberOfCameras at start (UnsatisfiedLinkError, matrix
// run 50664023962). The camera2 API (CameraManager) already sees no camera
// service and lists no camera. See art/framework/MEDIA-HOST.md.
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <atomic>
#include <cstdio>

namespace {
constexpr jint kEACCES=13;
jfieldID camera_context=nullptr;  // android.hardware.Camera.mNativeContext

void throw_runtime(JNIEnv* env,const char* message) {
    if(jclass type=env->FindClass("java/lang/RuntimeException")){env->ThrowNew(type,message);env->DeleteLocalRef(type);}
}
void log_line(const char* what) {
    std::fprintf(stderr,"ANDRODOS_CAMERA %s cameras=0 (no camera service)\n",what);std::fflush(stderr);
}
jint get_number_of_cameras(JNIEnv*,jclass,jobject,jint) {
    static std::atomic<bool> logged{false};if(!logged.exchange(true))log_line("getNumberOfCameras");
    return 0;
}
void get_camera_info(JNIEnv* env,jclass,jint,jint,jobject,jint,jobject) {
    throw_runtime(env,"Unknown camera ID");
}
jint native_setup(JNIEnv*,jobject,jobject,jint,jint,jboolean,jobject,jint) {
    log_line("connect");
    return -kEACCES;
}
void native_release(JNIEnv* env,jobject thiz) {
    env->SetLongField(thiz,camera_context,0);
}
void add_callback_buffer(JNIEnv*,jobject,jbyteArray,jint) {}
// get_native_camera(env, thiz, ...) with no JNICameraContext.
void released(JNIEnv* env){throw_runtime(env,"Camera is being used after Camera.release() was called");}
void released_void(JNIEnv* env,jobject){released(env);}
void released_surface(JNIEnv* env,jobject,jobject){released(env);}
void released_int(JNIEnv* env,jobject,jint){released(env);}
void released_flags(JNIEnv* env,jobject,jboolean,jboolean){released(env);}
void released_string(JNIEnv* env,jobject,jstring){released(env);}
jboolean released_preview_enabled(JNIEnv* env,jobject){released(env);return JNI_FALSE;}
jboolean released_shutter_sound(JNIEnv* env,jobject,jboolean){released(env);return JNI_FALSE;}
jstring released_parameters(JNIEnv* env,jobject){released(env);return nullptr;}
jint released_audio_restriction(JNIEnv* env,jobject){released(env);return -1;}

const JNINativeMethod camera_methods[]={
    MAKE_JNI_NATIVE_METHOD("_getNumberOfCameras","(Landroid/os/Parcel;I)I",get_number_of_cameras),
    MAKE_JNI_NATIVE_METHOD("_getCameraInfo","(IILandroid/os/Parcel;ILandroid/hardware/Camera$CameraInfo;)V",get_camera_info),
    MAKE_JNI_NATIVE_METHOD("native_setup","(Ljava/lang/Object;IIZLandroid/os/Parcel;I)I",native_setup),
    MAKE_JNI_NATIVE_METHOD("native_release","()V",native_release),
    MAKE_JNI_NATIVE_METHOD("setPreviewSurface","(Landroid/view/Surface;)V",released_surface),
    MAKE_JNI_NATIVE_METHOD("setPreviewTexture","(Landroid/graphics/SurfaceTexture;)V",released_surface),
    MAKE_JNI_NATIVE_METHOD("setPreviewCallbackSurface","(Landroid/view/Surface;)V",released_surface),
    MAKE_JNI_NATIVE_METHOD("startPreview","()V",released_void),
    MAKE_JNI_NATIVE_METHOD("_stopPreview","()V",released_void),
    MAKE_JNI_NATIVE_METHOD("previewEnabled","()Z",released_preview_enabled),
    MAKE_JNI_NATIVE_METHOD("setHasPreviewCallback","(ZZ)V",released_flags),
    MAKE_JNI_NATIVE_METHOD("_addCallbackBuffer","([BI)V",add_callback_buffer),
    MAKE_JNI_NATIVE_METHOD("native_autoFocus","()V",released_void),
    MAKE_JNI_NATIVE_METHOD("native_cancelAutoFocus","()V",released_void),
    MAKE_JNI_NATIVE_METHOD("native_takePicture","(I)V",released_int),
    MAKE_JNI_NATIVE_METHOD("native_setParameters","(Ljava/lang/String;)V",released_string),
    MAKE_JNI_NATIVE_METHOD("native_getParameters","()Ljava/lang/String;",released_parameters),
    MAKE_JNI_NATIVE_METHOD("reconnect","()V",released_void),
    MAKE_JNI_NATIVE_METHOD("lock","()V",released_void),
    MAKE_JNI_NATIVE_METHOD("unlock","()V",released_void),
    MAKE_JNI_NATIVE_METHOD("startSmoothZoom","(I)V",released_int),
    MAKE_JNI_NATIVE_METHOD("stopSmoothZoom","()V",released_void),
    MAKE_JNI_NATIVE_METHOD("setDisplayOrientation","(I)V",released_int),
    MAKE_JNI_NATIVE_METHOD("_enableShutterSound","(Z)Z",released_shutter_sound),
    MAKE_JNI_NATIVE_METHOD("_startFaceDetection","(I)V",released_int),
    MAKE_JNI_NATIVE_METHOD("_stopFaceDetection","()V",released_void),
    MAKE_JNI_NATIVE_METHOD("enableFocusMoveCallback","(I)V",released_int),
    MAKE_JNI_NATIVE_METHOD("setAudioRestriction","(I)V",released_int),
    MAKE_JNI_NATIVE_METHOD("getAudioRestriction","()I",released_audio_restriction),
};
}  // namespace

// AndroidRuntime's register_android_hardware_Camera: the context field it
// uses, then the table (the other fields it looks up serve only callbacks of
// a connected camera).
bool AndroDosRegisterCamera(JNIEnv* env) {
    jclass type=env->FindClass("android/hardware/Camera");if(!type)return false;
    camera_context=env->GetFieldID(type,"mNativeContext","J");
    const bool bound=camera_context && env->RegisterNatives(type,camera_methods,sizeof(camera_methods)/sizeof(camera_methods[0]))==JNI_OK;
    env->DeleteLocalRef(type);
    return bound && !env->ExceptionCheck();
}
