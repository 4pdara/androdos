// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libmedia_jni for this engine (art/framework/MEDIA-HOST.md, milestones 2 and 3).
// android.media.MediaCodec, MediaExtractor, MediaCodecList, MediaMuxer and
// MediaPlayer (and MediaRecorder) load "media_jni"; the engine's loader resolves it to
// libmedia_jni.so beside the engine, whose JNI_OnLoad (media_jni_stub.cpp)
// calls AndroDosMediaJniOnLoad here, in the resource provider that holds the
// media code. It runs libmedia_jni's original JNI_OnLoad
// (android_media_MediaPlayer.cpp), which registers the media classes as on
// Android; MediaDrm, MediaCrypto, MediaSync, MediaDescrambler, the tuner and
// MTP are not served yet.
//
// It also gives the media JNI the core/jni bridges it calls: Java Surfaces
// over the compositor's queues as codec output Surfaces (milestone 3); and,
// for objects not served, HardwareBuffers (no gralloc buffers), MediaCrypto
// (no DRM HAL), MediaDescrambler (no CAS HAL) and Java Binder objects (no
// native libbinder).
#include <jni.h>
#include <nativehelper/JNIHelp.h>
#include <utils/AndroidThreads.h>
#include <utils/Log.h>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>

#include <android_util_Binder.h>
#include <android_media_MediaCrypto.h>
#include <android_media_MediaDescrambler.h>
#include <android_runtime/android_hardware_HardwareBuffer.h>
#include <android_runtime/android_view_Surface.h>
#include <camera/Camera.h>
#include <mediadrm/ICrypto.h>
#include <android/hardware/cas/native/1.0/IDescrambler.h>
#include <media/stagefright/PersistentSurface.h>
#include <windows.h>
#include "framework_gpu.h"
#include "encoder/video_encoder.h"
#include "host_surface.h"
#include "image_reader.h"

extern "C" void AndroDosMediaHostInit();

// Defined at global scope by the original JNI files.
int register_android_media_MediaCodec(JNIEnv* env);
int register_android_media_MediaExtractor(JNIEnv* env);
int register_android_media_MediaCodecList(JNIEnv* env);
int register_android_media_MediaMuxer(JNIEnv* env);

namespace android {

sp<IBinder> ibinderForJavaObject(JNIEnv*, jobject) { return nullptr; }

// Media milestone 3: a Java Surface over a compositor queue (a SurfaceView's,
// a window's) as a native Surface a codec renders into (jni/host_surface.h).
// The compositor's bridge is AndroDosArtVm.dll's (framework_surface.cpp).
namespace {
const AndroDosNativeWindowBridge* WindowBridge() {
    static const AndroDosNativeWindowBridge* bridge = [] {
        HMODULE vm = GetModuleHandleW(L"AndroDosArtVm.dll");
        using Get = const AndroDosNativeWindowBridge* (*)();
        auto get = vm ? reinterpret_cast<Get>(GetProcAddress(vm, "AndroDosArtVmNativeWindowBridge")) : nullptr;
        return get ? get() : nullptr;
    }();
    return bridge;
}
}  // namespace

sp<HostSurfaceProducer> HostSurfaceProducer::FromJava(JNIEnv* env, jobject surface) {
    const AndroDosNativeWindowBridge* bridge = WindowBridge();
    void* window = bridge && env && surface ? bridge->acquire(env, surface) : nullptr;
    // One line per Surface a codec or a player is given (the media tests read it).
    std::fprintf(stderr, "ANDRODOS_MEDIA_SURFACE bridge=%d acquired=%d\n", bridge ? 1 : 0, window ? 1 : 0);
    std::fflush(stderr);
    if (!window) return nullptr;
    return sp<HostSurfaceProducer>(new HostSurfaceProducer(bridge, window));
}
sp<HostSurfaceProducer> HostSurfaceProducer::FromQueue(void* queue) {
    std::fprintf(stderr, "ANDRODOS_MEDIA_SURFACE queue=%d\n", queue ? 1 : 0);
    std::fflush(stderr);
    return queue ? sp<HostSurfaceProducer>(new HostSurfaceProducer(WindowBridge(), queue)) : nullptr;
}
HostSurfaceProducer::~HostSurfaceProducer() {
    static_cast<const AndroDosNativeWindowBridge*>(mBridge)->release(mWindow);
}
// A codec decides the size of its buffers: an ImageReader's own is only what a producer without one gets, and Flutter's
// video player makes its reader 1x1. An encoder's input is of the size it was configured with: scaled to it.
bool HostSurfaceProducer::size(int* width, int* height) const {
    const auto* bridge = static_cast<const AndroDosNativeWindowBridge*>(mBridge);
    const auto* taker = static_cast<const AndroDosPictureTaker*>(bridge->image_context(mWindow));
    if (taker && !taker->waits()) return false;
    return bridge->size(mWindow, width, height) == 1;
}
bool HostSurfaceProducer::post(const uint32_t* bgra, int width, int height) const {
    return static_cast<const AndroDosNativeWindowBridge*>(mBridge)->post(mWindow, bgra, width, height, -2) == 1;   // -2: a media producer's picture
}

sp<Surface> android_view_Surface_getSurface(JNIEnv* env, jobject surface) {
    sp<HostSurfaceProducer> producer = HostSurfaceProducer::FromJava(env, surface);
    return producer != nullptr ? sp<Surface>::make(producer, true) : nullptr;
}
// Only an encoder's input is made into a Java Surface.
jobject android_view_Surface_createFromIGraphicBufferProducer(JNIEnv* env, const sp<IGraphicBufferProducer>& producer) {
    void* queue = producer != nullptr ? producer->hostQueue() : nullptr;
    return queue ? WindowBridge()->queue_surface(env, queue) : nullptr;
}
bool android_view_Surface_isInstanceOf(JNIEnv*, jobject) { return false; }

AHardwareBuffer* android_hardware_HardwareBuffer_getNativeHardwareBuffer(JNIEnv*, jobject) { return nullptr; }
jobject android_hardware_HardwareBuffer_createFromAHardwareBuffer(JNIEnv*, AHardwareBuffer*) { return nullptr; }

sp<ICrypto> JCrypto::GetCrypto(JNIEnv*, jobject) { return nullptr; }
bool JCrypto::IsCryptoSchemeSupported(const uint8_t[16]) { return false; }

sp<IDescrambler> GetDescrambler(JNIEnv*, jobject) { return nullptr; }

// MediaDrm's JNI maps DRM HAL errors to MediaDrm's Java error codes; the
// media JNI reports crypto errors through it. No DRM session exists here, so
// no DRM error arises: other errors pass through as MediaDrm's does for them.
jint MediaErrorToJavaError(status_t err) { return static_cast<jint>(err); }

// core/jni's createJavaParcelObject: Parcel.obtain().
jobject createJavaParcelObject(JNIEnv* env) {
    jclass type = env->FindClass("android/os/Parcel");
    if (!type) return nullptr;
    jmethodID obtain = env->GetStaticMethodID(type, "obtain", "()Landroid/os/Parcel;");
    jobject parcel = obtain ? env->CallStaticObjectMethod(type, obtain) : nullptr;
    env->DeleteLocalRef(type);
    return parcel;
}
sp<hardware::ICamera> Camera::remote() const { return mRemote; }
sp<ICameraRecordingProxy> Camera::getRecordingProxy() const { return nullptr; }
}  // namespace android

// For the camera's video profiles (camera_host.cpp).
bool AndroDosVideoEncoderAvailable() { return android::VideoEncoder::Available(); }

// android_hardware_Camera.cpp's, for MediaRecorder.setCamera: the camera the
// token names, or the exception of one that was released.
struct JNICameraContext;
int64_t AndroDosCameraToken(JNIEnv* env, jobject camera);  // camera_runtime.cpp
android::sp<android::Camera> get_native_camera(JNIEnv* env, jobject camera, JNICameraContext**) {
    const int64_t token = AndroDosCameraToken(env, camera);
    return token ? new android::Camera(token) : nullptr;
}

namespace {
// AndroidRuntime's javaCreateThreadEtc: libutils threads made with
// canCallJava (the media JNI's ALooper threads, which call MediaCodec.Callback
// and read MediaDataSource) run attached to the VM. Attached as daemons, so a
// codec the app never released does not hold the VM at exit.
std::atomic<JavaVM*> java_vm{nullptr};
struct JavaThread {
    android_thread_func_t entry;
    void* data;
    std::string name;
};
int JavaThreadShell(void* argument) {
    JavaThread* thread = static_cast<JavaThread*>(argument);
    JavaVM* vm = java_vm.load(std::memory_order_acquire);
    JNIEnv* env = nullptr;
    JavaVMAttachArgs args{JNI_VERSION_1_4, const_cast<char*>(thread->name.c_str()), nullptr};
    const bool attached = vm && vm->AttachCurrentThreadAsDaemon(&env, &args) == JNI_OK;
    const int result = thread->entry(thread->data);
    if (attached) vm->DetachCurrentThread();
    delete thread;
    return result;
}
int JavaCreateThread(android_thread_func_t entry, void* data, const char* name, int32_t priority, size_t stackSize,
                     android_thread_id_t* id) {
    auto* thread = new JavaThread{entry, data, name ? name : "media"};
    const int created = androidCreateRawThreadEtc(JavaThreadShell, thread, name, priority, stackSize, id);
    if (!created) delete thread;
    return created;
}
// What both media libraries need before their natives run: the VM for
// canCallJava threads and the host's media configuration (extractors).
void MediaHostReady(JavaVM* vm) {
    static std::once_flag once;
    std::call_once(once, [vm] {
        java_vm.store(vm, std::memory_order_release);
        androidSetCreateThreadFunc(JavaCreateThread);
    });
    AndroDosMediaHostInit();
}
}  // namespace
void AndroDosMediaHostReady(JavaVM* vm) { MediaHostReady(vm); }  // ndk_media.cpp

// android_media_SoundPool.cpp's own JNI_OnLoad (renamed by the build). It is
// defined with jni.h's JNICALL, which in this engine's nativehelper view is
// the VM's calling convention (System V), so it is declared the same way.
extern "C" jint JNICALL AndroDosSoundPoolJniOnLoad(JavaVM* vm, void* reserved);

extern "C" JavaVM* AndroDosMediaJavaVm() { return java_vm.load(std::memory_order_acquire); }

// Milestone 3: libmedia_jni's own JNI_OnLoad (android_media_MediaPlayer.cpp,
// renamed AndroDosMediaPlayerJniOnLoad) registers the media classes, as on
// Android: MediaPlayer, MediaRecorder, MediaCodec, MediaExtractor,
// MediaMuxer, MediaMetadataRetriever and MediaCodecList here. The classes this engine
// does not serve register nothing here (the functions below); those an app can reach are
// answered as on a device without the feature (../absent_features.cpp).
extern "C" jint JNICALL AndroDosMediaPlayerJniOnLoad(JavaVM* vm, void* reserved);
int register_android_media_JetPlayer(JNIEnv*) { return 0; }
int register_android_media_ResampleInputStream(JNIEnv*) { return 0; }
int register_android_media_MediaProfiles(JNIEnv*) { return 0; }
int register_android_mtp_MtpDatabase(JNIEnv*) { return 0; }
int register_android_mtp_MtpDevice(JNIEnv*) { return 0; }
int register_android_mtp_MtpServer(JNIEnv*) { return 0; }
int register_android_media_MediaSync(JNIEnv*) { return 0; }
int register_android_media_Crypto(JNIEnv*) { return 0; }
int register_android_media_Drm(JNIEnv*) { return 0; }
int register_android_media_Descrambler(JNIEnv*) { return 0; }
int register_android_media_MediaHTTPConnection(JNIEnv*) { return 0; }

extern "C" __declspec(dllexport) jint AndroDosMediaJniOnLoad(JavaVM* vm) {
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_4) != JNI_OK) return -1;
    MediaHostReady(vm);
    std::fprintf(stderr, "ANDRODOS_MEDIA_JNI library=media_jni\n");
    std::fflush(stderr);
    const jint version = AndroDosMediaPlayerJniOnLoad(vm, nullptr);
    if (version < 0) ALOGE("media JNI registration failed");
    return version;
}

// libsoundpool.so's JNI_OnLoad (stub/media_jni_stub.cpp) forwards here.
extern "C" __declspec(dllexport) jint AndroDosSoundPoolOnLoad(JavaVM* vm) {
    MediaHostReady(vm);
    std::fprintf(stderr, "ANDRODOS_MEDIA_JNI library=soundpool\n");
    std::fflush(stderr);
    return AndroDosSoundPoolJniOnLoad(vm, nullptr);
}
