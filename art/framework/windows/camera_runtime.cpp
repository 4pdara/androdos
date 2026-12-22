// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): android.hardware.Camera's natives (frameworks/base
// core/jni/android_hardware_Camera.cpp, registered by AndroidRuntime) over the
// PC's webcam (art/framework/CAMERA-HOST.md). The original JNI asks the camera
// service (libcamera_client); here com.androdos.host.HostLegacyCamera does its
// part, and mNativeContext holds the token it gave this Camera.
// Without the host's classes, and on a PC without a webcam, every answer is the
// original JNI's when the service reports no camera:
// - _getNumberOfCameras: 0;
// - _getCameraInfo: RuntimeException "Unknown camera ID";
// - native_setup: an errno (Camera.java throws "Fail to connect to camera
//   service" for EACCES, "Camera initialization failed" for ENODEV);
// - native_release and _addCallbackBuffer: no native context, nothing to do;
// - every other native with no context: RuntimeException "Camera is being used
//   after Camera.release() was called".
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <iterator>

namespace {
constexpr jint kENODEV=19;
jfieldID camera_context=nullptr;  // android.hardware.Camera.mNativeContext
jclass camera_class=nullptr,host_class=nullptr;
jmethodID camera_event=nullptr;
// HostLegacyCamera's static methods, in the order of the table below.
enum Call {kCount,kInfo,kSetup,kRelease,kPreviewSurface,kPreviewTexture,kCallbackSurface,kStart,kStop,kEnabled,kCallback,kBuffer,kFocus,kPhoto,
    kSetParameters,kGetParameters,kReconnect,kOrientation,kUnsupported,kNothing,kAllowed,kRecorder,kRecord,kCalls};
struct Method {const char *name,*signature;};
constexpr Method kMethods[]={{"count","()I"},{"info","(ILandroid/hardware/Camera$CameraInfo;)Z"},{"setup","(Ljava/lang/Object;I)J"},{"release","(J)V"},
    {"setPreviewSurface","(JLandroid/view/Surface;)V"},{"setPreviewTexture","(JLandroid/graphics/SurfaceTexture;)V"},
    {"setPreviewCallbackSurface","(JLandroid/view/Surface;)V"},{"startPreview","(J)V"},{"stopPreview","(J)V"},{"previewEnabled","(J)Z"},
    {"setHasPreviewCallback","(JZZ)V"},{"addCallbackBuffer","(J[BI)V"},{"autoFocus","(J)V"},{"takePicture","(JI)V"},
    {"setParameters","(JLjava/lang/String;)V"},{"getParameters","(J)Ljava/lang/String;"},{"reconnect","(J)V"},{"setDisplayOrientation","(JI)V"},
    {"unsupported","(JLjava/lang/String;)V"},{"nothing","(J)V"},{"allowed","()Z"},{"openRecorder","(ILandroid/view/Surface;)J"},{"record","(JLandroid/view/Surface;III)Z"}};
static_assert(std::size(kMethods)==kCalls);
jmethodID calls[kCalls]{};

void throw_runtime(JNIEnv* env,const char* message) {
    if(jclass type=env->FindClass("java/lang/RuntimeException")){env->ThrowNew(type,message);env->DeleteLocalRef(type);}
}
// get_native_camera: the token, or 0 with the exception a released Camera gets.
jlong camera_of(JNIEnv* env,jobject self) {
    const jlong token=env->GetLongField(self,camera_context);
    if(!token || !host_class){throw_runtime(env,"Camera is being used after Camera.release() was called");return 0;}
    return token;
}
template<Call call,typename... Arguments> void forward(JNIEnv* env,jobject self,Arguments... arguments) {
    if(const jlong token=camera_of(env,self))env->CallStaticVoidMethod(host_class,calls[call],token,arguments...);
}
// The same as a native of exactly these arguments.
template<Call call,typename... Arguments> struct Forward {
    static void native(JNIEnv* env,jobject self,Arguments... arguments){forward<call>(env,self,arguments...);}
};
template<Call call> using Plain=Forward<call>;  // no comma in the macro below
template<Call call> using Object=Forward<call,jobject>;
template<Call call> using Text=Forward<call,jstring>;
template<Call call> using Int=Forward<call,jint>;

jint get_number_of_cameras(JNIEnv* env,jclass,jobject,jint){return host_class?env->CallStaticIntMethod(host_class,calls[kCount]):0;}
void get_camera_info(JNIEnv* env,jclass,jint id,jint,jobject,jint,jobject info) {
    const bool known=host_class && env->CallStaticBooleanMethod(host_class,calls[kInfo],id,info);
    if(!known && !env->ExceptionCheck())throw_runtime(env,"Unknown camera ID");
}
jint native_setup(JNIEnv* env,jobject self,jobject weak,jint id,jint,jboolean,jobject,jint) {
    const jlong token=host_class?env->CallStaticLongMethod(host_class,calls[kSetup],weak,id):-kENODEV;
    if(env->ExceptionCheck())return -kENODEV;
    if(token<=0)return static_cast<jint>(token);
    env->SetLongField(self,camera_context,token);return 0;
}
void native_release(JNIEnv* env,jobject self) {
    const jlong token=env->GetLongField(self,camera_context);if(!token)return;
    env->SetLongField(self,camera_context,0);
    env->CallStaticVoidMethod(host_class,calls[kRelease],token);
}
void add_callback_buffer(JNIEnv* env,jobject self,jbyteArray buffer,jint type) {
    if(env->GetLongField(self,camera_context))forward<kBuffer>(env,self,buffer,type);
}
void set_preview_callback(JNIEnv* env,jobject self,jboolean installed,jboolean manual){forward<kCallback>(env,self,static_cast<jint>(installed),static_cast<jint>(manual));}
jboolean preview_enabled(JNIEnv* env,jobject self) {
    const jlong token=camera_of(env,self);return token?env->CallStaticBooleanMethod(host_class,calls[kEnabled],token):JNI_FALSE;
}
jstring get_parameters(JNIEnv* env,jobject self) {
    const jlong token=camera_of(env,self);return token?static_cast<jstring>(env->CallStaticObjectMethod(host_class,calls[kGetParameters],token)):nullptr;
}
void unsupported(JNIEnv* env,jobject self,const char* what) {
    jstring text=env->NewStringUTF(what);if(text)forward<kUnsupported>(env,self,text);
}
void start_zoom(JNIEnv* env,jobject self,jint){unsupported(env,self,"start smooth zoom");}
void start_faces(JNIEnv* env,jobject self,jint){unsupported(env,self,"start face detection");}
jboolean shutter_sound(JNIEnv* env,jobject self,jboolean){forward<kNothing>(env,self);return env->ExceptionCheck()?JNI_FALSE:JNI_TRUE;}
void nothing_int(JNIEnv* env,jobject self,jint){forward<kNothing>(env,self);}
jint audio_restriction(JNIEnv* env,jobject self){forward<kNothing>(env,self);return 0;}

const JNINativeMethod camera_methods[]={
    MAKE_JNI_NATIVE_METHOD("_getNumberOfCameras","(Landroid/os/Parcel;I)I",get_number_of_cameras),
    MAKE_JNI_NATIVE_METHOD("_getCameraInfo","(IILandroid/os/Parcel;ILandroid/hardware/Camera$CameraInfo;)V",get_camera_info),
    MAKE_JNI_NATIVE_METHOD("native_setup","(Ljava/lang/Object;IIZLandroid/os/Parcel;I)I",native_setup),
    MAKE_JNI_NATIVE_METHOD("native_release","()V",native_release),
    MAKE_JNI_NATIVE_METHOD("setPreviewSurface","(Landroid/view/Surface;)V",Object<kPreviewSurface>::native),
    MAKE_JNI_NATIVE_METHOD("setPreviewTexture","(Landroid/graphics/SurfaceTexture;)V",Object<kPreviewTexture>::native),
    MAKE_JNI_NATIVE_METHOD("setPreviewCallbackSurface","(Landroid/view/Surface;)V",Object<kCallbackSurface>::native),
    MAKE_JNI_NATIVE_METHOD("startPreview","()V",Plain<kStart>::native),
    MAKE_JNI_NATIVE_METHOD("_stopPreview","()V",Plain<kStop>::native),
    MAKE_JNI_NATIVE_METHOD("previewEnabled","()Z",preview_enabled),
    MAKE_JNI_NATIVE_METHOD("setHasPreviewCallback","(ZZ)V",set_preview_callback),
    MAKE_JNI_NATIVE_METHOD("_addCallbackBuffer","([BI)V",add_callback_buffer),
    MAKE_JNI_NATIVE_METHOD("native_autoFocus","()V",Plain<kFocus>::native),
    MAKE_JNI_NATIVE_METHOD("native_cancelAutoFocus","()V",Plain<kNothing>::native),
    MAKE_JNI_NATIVE_METHOD("native_takePicture","(I)V",Int<kPhoto>::native),
    MAKE_JNI_NATIVE_METHOD("native_setParameters","(Ljava/lang/String;)V",Text<kSetParameters>::native),
    MAKE_JNI_NATIVE_METHOD("native_getParameters","()Ljava/lang/String;",get_parameters),
    MAKE_JNI_NATIVE_METHOD("reconnect","()V",Plain<kReconnect>::native),
    MAKE_JNI_NATIVE_METHOD("lock","()V",Plain<kNothing>::native),
    MAKE_JNI_NATIVE_METHOD("unlock","()V",Plain<kNothing>::native),
    MAKE_JNI_NATIVE_METHOD("startSmoothZoom","(I)V",start_zoom),
    MAKE_JNI_NATIVE_METHOD("stopSmoothZoom","()V",Plain<kNothing>::native),
    MAKE_JNI_NATIVE_METHOD("setDisplayOrientation","(I)V",Int<kOrientation>::native),
    MAKE_JNI_NATIVE_METHOD("_enableShutterSound","(Z)Z",shutter_sound),
    MAKE_JNI_NATIVE_METHOD("_startFaceDetection","(I)V",start_faces),
    MAKE_JNI_NATIVE_METHOD("_stopFaceDetection","()V",Plain<kNothing>::native),
    MAKE_JNI_NATIVE_METHOD("enableFocusMoveCallback","(I)V",nothing_int),
    MAKE_JNI_NATIVE_METHOD("setAudioRestriction","(I)V",nothing_int),
    MAKE_JNI_NATIVE_METHOD("getAudioRestriction","()I",audio_restriction),
};

// HostLegacyCamera.event: Camera.postEventFromNative is private.
void host_event(JNIEnv* env,jclass,jobject camera,jint what,jint arg1,jint arg2,jobject data) {
    env->CallStaticVoidMethod(camera_class,camera_event,camera,what,arg1,arg2,data);
}
const JNINativeMethod host_methods[]={MAKE_JNI_NATIVE_METHOD("event","(Ljava/lang/Object;IIILjava/lang/Object;)V",host_event)};

bool bind_host(JNIEnv* env) {
    jclass host=env->FindClass("com/androdos/host/HostLegacyCamera");
    if(!host){env->ExceptionClear();return true;}  // the Framework's own probes: no camera
    bool bound=env->RegisterNatives(host,host_methods,1)==JNI_OK;
    for(int i=0;bound && i<kCalls;++i)bound=(calls[i]=env->GetStaticMethodID(host,kMethods[i].name,kMethods[i].signature))!=nullptr;
    if(bound)host_class=static_cast<jclass>(env->NewGlobalRef(host));
    env->DeleteLocalRef(host);return host_class!=nullptr;
}
}  // namespace

// ---- MediaRecorder (mediacodec/jni/media_recorder.cpp), on a thread of the VM.
// No exception is left behind except by the first.
namespace {
bool failed(JNIEnv* env){if(!env->ExceptionCheck())return false;env->ExceptionDescribe();env->ExceptionClear();return true;}
}
// The token of an opened Camera; 0 with the exception a released one gets.
int64_t AndroDosCameraToken(JNIEnv* env,jobject camera){return camera_of(env,camera);}
// The user's decision about the camera; asks for an app that cannot ask itself.
bool AndroDosCameraAllowed(JNIEnv* env) {
    if(!host_class)return false;
    const bool allowed=env->CallStaticBooleanMethod(host_class,calls[kAllowed]);return !failed(env) && allowed;
}
// A camera of the recorder's own, for an app that gave it none: its token, or a negative errno.
int64_t AndroDosRecorderCamera(JNIEnv* env,int id,jobject preview) {
    if(!host_class)return -kENODEV;
    const jlong token=env->CallStaticLongMethod(host_class,calls[kRecorder],static_cast<jint>(id),preview);return failed(env)?-kENODEV:token;
}
void AndroDosRecorderCameraRelease(JNIEnv* env,int64_t token){env->CallStaticVoidMethod(host_class,calls[kRelease],static_cast<jlong>(token));failed(env);}
// Its pictures also go to the surface (then the camera's to release), or no longer: null.
bool AndroDosCameraRecord(JNIEnv* env,int64_t token,jobject surface,int width,int height,int fps) {
    const bool recording=env->CallStaticBooleanMethod(host_class,calls[kRecord],static_cast<jlong>(token),surface,static_cast<jint>(width),static_cast<jint>(height),static_cast<jint>(fps));
    return !failed(env) && recording;
}

// AndroidRuntime's register_android_hardware_Camera: the context field and the
// event method it uses, then the table.
bool AndroDosRegisterCamera(JNIEnv* env) {
    jclass type=env->FindClass("android/hardware/Camera");if(!type)return false;
    camera_context=env->GetFieldID(type,"mNativeContext","J");
    if(camera_context)camera_event=env->GetStaticMethodID(type,"postEventFromNative","(Ljava/lang/Object;IIILjava/lang/Object;)V");
    if(camera_event)camera_class=static_cast<jclass>(env->NewGlobalRef(type));
    const bool bound=camera_class && env->RegisterNatives(type,camera_methods,sizeof(camera_methods)/sizeof(camera_methods[0]))==JNI_OK;
    env->DeleteLocalRef(type);
    return bound && !env->ExceptionCheck() && bind_host(env) && !env->ExceptionCheck();
}
