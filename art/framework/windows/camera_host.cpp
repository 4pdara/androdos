// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The app's side of the PC's webcam (art/framework/CAMERA-HOST.md):
// ANDRODOS_CAMERA=<requests>,<answers>,<engine pid>, one line written, one line
// read (engine/src/camera.cpp), and the ring of pictures the engine writes,
// mapped for reading only. The natives of com.androdos.host.HostCamera give
// the newest picture to the app's surfaces and arrays; it stays in memory.
// Also android.hardware.camera2.utils.SurfaceUtils, which asks what a Surface
// is (android_hardware_camera2_utils_SurfaceUtils.cpp), and CamcorderProfile and
// CameraProfile (android_media_MediaProfiles.cpp): CameraX asks which videos the
// camera can record.
#include "image_reader.h"
#include "../../windows/java/framework_gpu.h"
#include "../../../engine/src/camera_frame.h"
#include <nativehelper/jni_macros.h>
#include <system/graphics.h>
#include <cstdio>
#include <cwchar>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#ifdef ANDRODOS_MEDIA_CODEC
bool AndroDosVideoEncoderAvailable();  // mediacodec/jni/media_jni.cpp
#endif

namespace {
namespace cam=androdos::camera;
// HostCamera's results of open.
constexpr jint kOpened=0,kDenied=1,kNone=2,kBusy=3,kBlocked=4,kFailed=5;

constexpr uint64_t kUsageTexture=0x100,kUsageComposer=0x800;  // GRALLOC_USAGE_HW_*

struct Channel {HANDLE requests=nullptr,answers=nullptr;};
const Channel& channel() {
    static const Channel value=[] {
        Channel c;wchar_t text[80]{};
        const DWORD length=GetEnvironmentVariableW(L"ANDRODOS_CAMERA",text,80);
        unsigned long long requests=0,answers=0,engine=0;wchar_t end=0;
        if(length==0 || length>=80 || swscanf(text,L"%llu,%llu,%llu%lc",&requests,&answers,&engine,&end)!=3 || !requests || !answers)return c;
        c.requests=reinterpret_cast<HANDLE>(static_cast<uintptr_t>(requests));c.answers=reinterpret_cast<HANDLE>(static_cast<uintptr_t>(answers));
        return c;
    }();
    return value;
}
// The engine's answer to one line, or empty.
std::string request(const std::string& line) {
    const Channel& c=channel();if(!c.requests)return {};
    static std::mutex& turn=*new std::mutex;std::lock_guard<std::mutex> hold(turn);
    const std::string text=line+"\n";DWORD count=0;std::string answer;
    if(!WriteFile(c.requests,text.data(),static_cast<DWORD>(text.size()),&count,nullptr) || count!=text.size())return {};
    for(char next=0;answer.size()<256;answer+=next)
        if(!ReadFile(c.answers,&next,1,&count,nullptr) || count!=1 || next=='\n')break;
    return answer;
}

const void* ring=nullptr;HANDLE arrived=nullptr;
// The newest picture taken, whole for whoever still reads it.
std::mutex picture_lock;
std::shared_ptr<cam::Picture> newest;
std::shared_ptr<const cam::Picture> current(){std::lock_guard<std::mutex> hold(picture_lock);return newest;}

const AndroDosNativeWindowBridge* window_bridge() {
    static const AndroDosNativeWindowBridge* bridge=[]()->const AndroDosNativeWindowBridge* {
        HMODULE vm=GetModuleHandleW(L"AndroDosArtVm.dll");
        using Get=const AndroDosNativeWindowBridge* (*)();
        auto get=vm?reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(vm,"AndroDosArtVmNativeWindowBridge"))):nullptr;
        return get?get():nullptr;
    }();
    return bridge;
}
// A Surface's queue while a picture goes to it.
struct Window {
    const AndroDosNativeWindowBridge* bridge=window_bridge();void* queue=nullptr;
    int width=0,height=0,format=0,kind=0;uint64_t id=0;bool usable=false;
    Window(JNIEnv* env,jobject surface) {
        queue=bridge && surface?bridge->acquire(env,surface):nullptr;
        if(queue)usable=bridge->facts(queue,&format,&kind,&id) && bridge->size(queue,&width,&height);
    }
    ~Window(){if(queue)bridge->release(queue);}
    Window(const Window&)=delete;Window& operator=(const Window&)=delete;
};

jint count(JNIEnv*,jclass){return request("cameras")=="cameras 1"?1:0;}
jint open(JNIEnv*,jclass,jint width,jint height,jint fps) {
    if(!cam::valid_size(width,height) || fps<1 || fps>60)return kFailed;
    const std::string answer=request("open "+std::to_string(width)+" "+std::to_string(height)+" "+std::to_string(fps));
    unsigned w=0,h=0,rate=0;unsigned long long section=0,event=0;
    if(std::sscanf(answer.c_str(),"opened %u %u %u %llu %llu",&w,&h,&rate,&section,&event)==5) {
        std::lock_guard<std::mutex> hold(picture_lock);
        if(!ring) {  // the same handles for the whole run
            ring=MapViewOfFile(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(section)),FILE_MAP_READ,0,0,cam::kRingBytes);
            arrived=reinterpret_cast<HANDLE>(static_cast<uintptr_t>(event));
        }
        if(ring)return kOpened;
        request("close");return kFailed;
    }
    return answer=="denied"?kDenied:answer=="none"?kNone:answer=="busy"?kBusy:answer=="blocked"?kBlocked:kFailed;
}
void close(JNIEnv*,jclass){request("close");}
// The number of a picture above after, now the current one; 0 when none came in
// time; -1 when the webcam is gone.
jlong next(JNIEnv*,jclass,jlong after,jint milliseconds) {
    if(!ring)return -1;
    const ULONGLONG end=GetTickCount64()+static_cast<ULONGLONG>(milliseconds<0?0:milliseconds);
    for(;;) {
        static std::shared_ptr<cam::Picture>& spare=*new std::shared_ptr<cam::Picture>;  // one thread waits at a time (HostCameraLoop)
        if(!spare || spare.use_count()>1)spare=std::make_shared<cam::Picture>();
        if(cam::take(ring,static_cast<uint64_t>(after),*spare)) {
            std::lock_guard<std::mutex> hold(picture_lock);std::swap(newest,spare);return static_cast<jlong>(newest->number);
        }
        if(static_cast<const cam::Header*>(ring)->state.load()!=cam::kStreaming)return -1;
        const ULONGLONG now=GetTickCount64();if(now>=end)return 0;
        WaitForSingleObject(arrived,static_cast<DWORD>(end-now));
    }
}
jlong time_of(JNIEnv*,jclass){const auto picture=current();return picture?picture->time_ns:0;}
bool turn(jint degrees){return degrees==0 || degrees==90 || degrees==180 || degrees==270;}

// The current picture, cut to the shape of a width x height stream, to a
// Surface: 1 taken, 0 dropped (the app holds every image), -1 no such surface.
// A window's queue has its own size, which the picture is stretched to, as the
// system scales a preview to its SurfaceView.
jint post(JNIEnv* env,jclass,jobject surface,jint width,jint height,jint degrees,jboolean mirror) {
    Window window(env,surface);if(!window.usable || !cam::valid_size(width,height) || !turn(degrees))return -1;
    const auto picture=current();if(!picture)return 0;
    if(window.kind==2) {
        void* reader=window.bridge->image_context(window.queue);if(!reader)return -1;
        const uint8_t* nv21=picture->nv21.data();std::vector<uint8_t> scaled;
        if(static_cast<uint32_t>(width)!=picture->width || static_cast<uint32_t>(height)!=picture->height) {
            scaled.resize(cam::nv21_bytes(width,height));cam::nv21_scaled(nv21,picture->width,picture->height,scaled.data(),width,height);nv21=scaled.data();
        }
        return AndroDosImagePostNv21(env,reader,nv21,width,height,picture->time_ns);
    }
    int ow=window.width,oh=window.height;
    if(window.kind==1){ow=cam::sideways(degrees)?height:width;oh=cam::sideways(degrees)?width:height;}
    std::vector<uint32_t> pixels(static_cast<size_t>(ow)*oh);
    cam::nv21_to_pixels(picture->nv21.data(),picture->width,picture->height,cam::middle(picture->width,picture->height,width,height),pixels.data(),ow,oh,degrees,mirror==JNI_TRUE,true);
    return window.bridge->post(window.queue,pixels.data(),ow,oh,-2)?1:-1;
}
jint post_jpeg(JNIEnv* env,jclass,jobject surface,jbyteArray file,jlong time_ns) {
    Window window(env,surface);void* reader=window.usable && window.kind==2 && file?window.bridge->image_context(window.queue):nullptr;if(!reader)return -1;
    std::vector<uint8_t> bytes(static_cast<size_t>(env->GetArrayLength(file)));
    env->GetByteArrayRegion(file,0,static_cast<jsize>(bytes.size()),reinterpret_cast<jbyte*>(bytes.data()));
    return AndroDosImagePostJpeg(env,reader,bytes.data(),bytes.size(),time_ns);
}
// NV21, or YV12 (rows a multiple of 16 bytes), of width x height at the start of out.
jboolean copy(JNIEnv* env,jclass,jbyteArray out,jint width,jint height,jboolean yv12) {
    const auto picture=current();
    if(!out || !cam::valid_size(width,height) || !picture)return JNI_FALSE;
    std::vector<uint8_t> nv21(cam::nv21_bytes(width,height));
    cam::nv21_scaled(picture->nv21.data(),picture->width,picture->height,nv21.data(),width,height);
    if(yv12){std::vector<uint8_t> planes;AndroDosNv21ToYv12(nv21.data(),width,height,planes);nv21.swap(planes);}
    if(static_cast<size_t>(env->GetArrayLength(out))<nv21.size())return JNI_FALSE;
    env->SetByteArrayRegion(out,0,static_cast<jsize>(nv21.size()),reinterpret_cast<const jbyte*>(nv21.data()));
    return env->ExceptionCheck()?JNI_FALSE:JNI_TRUE;
}
// Java colours of the current picture as a width x height photo, then turned.
jintArray pixels(JNIEnv* env,jclass,jint width,jint height,jint degrees) {
    const auto picture=current();
    if(!cam::valid_size(width,height) || !turn(degrees) || !picture)return nullptr;
    const int ow=cam::sideways(degrees)?height:width,oh=cam::sideways(degrees)?width:height;
    std::vector<uint32_t> colours(static_cast<size_t>(ow)*oh);
    cam::nv21_to_pixels(picture->nv21.data(),picture->width,picture->height,cam::middle(picture->width,picture->height,width,height),colours.data(),ow,oh,degrees,false,true);
    jintArray out=env->NewIntArray(static_cast<jsize>(colours.size()));
    if(out)env->SetIntArrayRegion(out,0,static_cast<jsize>(colours.size()),reinterpret_cast<const jint*>(colours.data()));
    return out;
}
void format_of(const Window& window,AndroDosImageFormat& format) {
    // A window's and a SurfaceTexture's buffers go to the GPU.
    format={window.width,window.height,window.format,0,kUsageTexture|(window.kind==0?kUsageComposer:0)};
    if(window.kind==2)if(void* reader=window.bridge->image_context(window.queue))AndroDosImageFormatOf(reader,&format);
    // A queue nobody gave a format has the default one.
    if(format.hal_format<=0)format.hal_format=HAL_PIXEL_FORMAT_RGBA_8888;
}
// {width, height, HAL format, 0 window | 1 SurfaceTexture | 2 ImageReader, dataspace}, or null for an abandoned Surface.
jintArray facts(JNIEnv* env,jclass,jobject surface) {
    const Window window(env,surface);if(!window.usable)return nullptr;
    AndroDosImageFormat format;format_of(window,format);
    const jint values[5]={window.width,window.height,format.hal_format,window.kind,format.dataspace};jintArray out=env->NewIntArray(5);
    if(out)env->SetIntArrayRegion(out,0,5,values);
    return out;
}
const JNINativeMethod host_methods[]={
    MAKE_JNI_NATIVE_METHOD("count","()I",count),
    MAKE_JNI_NATIVE_METHOD("open","(III)I",open),
    MAKE_JNI_NATIVE_METHOD("close","()V",close),
    MAKE_JNI_NATIVE_METHOD("next","(JI)J",next),
    MAKE_JNI_NATIVE_METHOD("time","()J",time_of),
    MAKE_JNI_NATIVE_METHOD("post","(Landroid/view/Surface;IIIZ)I",post),
    MAKE_JNI_NATIVE_METHOD("postJpeg","(Landroid/view/Surface;[BJ)I",post_jpeg),
    MAKE_JNI_NATIVE_METHOD("copy","([BIIZ)Z",copy),
    MAKE_JNI_NATIVE_METHOD("pixels","(III)[I",pixels),
    MAKE_JNI_NATIVE_METHOD("facts","(Landroid/view/Surface;)[I",facts),
};

// ---- android.hardware.camera2.utils.SurfaceUtils.

constexpr jint kBadValue=-22;  // utils/Errors.h BAD_VALUE
void throw_new(JNIEnv* env,const char* type,const char* message) {
    if(jclass c=env->FindClass(type)){env->ThrowNew(c,message);env->DeleteLocalRef(c);}
}
bool given(JNIEnv* env,jobject surface){if(!surface)throw_new(env,"java/lang/NullPointerException","surface");return surface!=nullptr;}
jint surface_type(JNIEnv* env,jclass,jobject surface) {
    if(!given(env,surface))return kBadValue;
    const Window window(env,surface);if(!window.usable)return kBadValue;
    AndroDosImageFormat format;format_of(window,format);return format.hal_format;
}
jint surface_dataspace(JNIEnv* env,jclass,jobject surface) {
    if(!given(env,surface))return kBadValue;
    const Window window(env,surface);if(!window.usable)return kBadValue;
    AndroDosImageFormat format;format_of(window,format);return format.dataspace;
}
jlong surface_usage(JNIEnv* env,jclass,jobject surface) {
    if(!given(env,surface))return kBadValue;
    const Window window(env,surface);
    if(!window.usable){throw_new(env,"java/lang/UnsupportedOperationException","Could not retrieve native window from surface.");return kBadValue;}
    AndroDosImageFormat format;format_of(window,format);return static_cast<jlong>(format.usage);
}
jint surface_dimens(JNIEnv* env,jclass,jobject surface,jintArray out) {
    if(!given(env,surface) || !out || env->GetArrayLength(out)<2)return kBadValue;
    const Window window(env,surface);if(!window.usable)return kBadValue;
    const jint size[2]={window.width,window.height};env->SetIntArrayRegion(out,0,2,size);return 0;
}
jlong surface_id(JNIEnv* env,jclass,jobject surface) {
    if(!given(env,surface))return 0;
    const Window window(env,surface);
    if(!window.queue)throw_new(env,"java/lang/IllegalArgumentException","Surface had no valid native Surface.");
    return static_cast<jlong>(window.id);
}
const JNINativeMethod surface_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeDetectSurfaceType","(Landroid/view/Surface;)I",surface_type),
    MAKE_JNI_NATIVE_METHOD("nativeDetectSurfaceDataspace","(Landroid/view/Surface;)I",surface_dataspace),
    MAKE_JNI_NATIVE_METHOD("nativeDetectSurfaceDimens","(Landroid/view/Surface;[I)I",surface_dimens),
    MAKE_JNI_NATIVE_METHOD("nativeDetectSurfaceUsageFlags","(Landroid/view/Surface;)J",surface_usage),
    MAKE_JNI_NATIVE_METHOD("nativeGetSurfaceId","(Landroid/view/Surface;)J",surface_id),
};

// ---- android.media.CamcorderProfile and CameraProfile.

void profiles_init(JNIEnv*,jclass){}
// What the recorder (mediacodec/jni/media_recorder.cpp) makes of the camera's
// own sizes: H.264 and AAC in MP4, only for a camera that is there and when
// Windows has an H.264 encoder.
struct Profile {jint quality,width,height,video_bits,audio_bits;};
constexpr Profile kProfiles[]={
    {2,176,144,192000,64000},{7,320,240,600000,96000},{3,352,288,1000000,96000},{4,720,480,4000000,128000},{5,1280,720,10000000,192000},{6,1920,1080,17000000,192000},
};
constexpr jint kLow=0,kHigh=1,kTimeLapse=1000;  // QUALITY_*; the time lapse ones are the same, without sound
constexpr jint kSeconds=30,kMp4=2,kFps=30,kH264=2,kAac=3,kRate=48000,kChannels=1;
bool videos() {
#ifdef ANDRODOS_MEDIA_CODEC
    static const bool available=count(nullptr,nullptr)>0 && AndroDosVideoEncoderAvailable();return available;
#else
    return false;
#endif
}
// Null: no such profile. Cameras 0 and 1 are the webcam (HostCamera.java).
const Profile* find_profile(jint camera,jint quality) {
    if(camera<0 || camera>1 || quality<0)return nullptr;
    if(quality>=kTimeLapse)quality-=kTimeLapse;
    if(quality==kLow)quality=std::begin(kProfiles)->quality;
    else if(quality==kHigh)quality=std::prev(std::end(kProfiles))->quality;
    for(const Profile& profile:kProfiles)if(profile.quality==quality)return videos()?&profile:nullptr;
    return nullptr;
}
jobject camcorder_profile(JNIEnv* env,jclass type,jint camera,jint quality) {
    const Profile* p=find_profile(camera,quality);
    if(!p){throw_new(env,"java/lang/RuntimeException","Error retrieving camcorder profile params");return nullptr;}
    const jmethodID constructor=env->GetMethodID(type,"<init>","(IIIIIIIIIIII)V");if(!constructor)return nullptr;
    return env->NewObject(type,constructor,kSeconds,quality,kMp4,kH264,p->video_bits,kFps,p->width,p->height,kAac,p->audio_bits,kRate,kChannels);
}
jobject camcorder_profiles(JNIEnv* env,jclass,jint camera,jint quality,jboolean) {
    const Profile* p=find_profile(camera,quality);if(!p)return nullptr;
    jclass video_type=env->FindClass("android/media/EncoderProfiles$VideoProfile");if(!video_type)return nullptr;
    jclass audio_type=env->FindClass("android/media/EncoderProfiles$AudioProfile");if(!audio_type)return nullptr;
    jclass type=env->FindClass("android/media/EncoderProfiles");if(!type)return nullptr;
    const jmethodID make_video=env->GetMethodID(video_type,"<init>","(IIIIIIIII)V");if(!make_video)return nullptr;
    const jmethodID make_audio=env->GetMethodID(audio_type,"<init>","(IIIII)V");if(!make_audio)return nullptr;
    const jmethodID make=env->GetMethodID(type,"<init>","(II[Landroid/media/EncoderProfiles$VideoProfile;[Landroid/media/EncoderProfiles$AudioProfile;)V");if(!make)return nullptr;
    // The codecs' profiles are the encoders' choice (-1); 4:2:0, 8 bits, no HDR.
    jobject video=env->NewObject(video_type,make_video,kH264,p->width,p->height,kFps,p->video_bits,-1,0,8,0);if(!video)return nullptr;
    jobject audio=env->NewObject(audio_type,make_audio,kAac,kChannels,kRate,p->audio_bits,-1);if(!audio)return nullptr;
    jobjectArray videos=env->NewObjectArray(1,video_type,video);if(!videos)return nullptr;
    jobjectArray audios=env->NewObjectArray(1,audio_type,audio);if(!audios)return nullptr;
    return env->NewObject(type,make,kSeconds,kMp4,videos,audios);
}
jboolean has_camcorder_profile(JNIEnv*,jclass,jint camera,jint quality){return find_profile(camera,quality)?JNI_TRUE:JNI_FALSE;}
constexpr jint kQualities[]={70,80,90};  // MediaProfiles' own when no file names others
jint quality_count(JNIEnv*,jclass,jint){return 3;}
jint quality_at(JNIEnv* env,jclass,jint,jint index) {
    if(index>=0 && index<3)return kQualities[index];
    throw_new(env,"java/lang/IllegalArgumentException","out of range");return -1;
}
const JNINativeMethod camcorder_methods[]={
    MAKE_JNI_NATIVE_METHOD("native_init","()V",profiles_init),
    MAKE_JNI_NATIVE_METHOD("native_get_camcorder_profile","(II)Landroid/media/CamcorderProfile;",camcorder_profile),
    MAKE_JNI_NATIVE_METHOD("native_get_camcorder_profiles","(IIZ)Landroid/media/EncoderProfiles;",camcorder_profiles),
    MAKE_JNI_NATIVE_METHOD("native_has_camcorder_profile","(II)Z",has_camcorder_profile),
};
const JNINativeMethod quality_methods[]={
    MAKE_JNI_NATIVE_METHOD("native_init","()V",profiles_init),
    MAKE_JNI_NATIVE_METHOD("native_get_num_image_encoding_quality_levels","(I)I",quality_count),
    MAKE_JNI_NATIVE_METHOD("native_get_image_encoding_quality_level","(II)I",quality_at),
};
template<size_t N> bool bind(JNIEnv* env,const char* name,const JNINativeMethod (&methods)[N]) {
    jclass type=env->FindClass(name);if(!type)return false;
    const bool bound=env->RegisterNatives(type,methods,static_cast<jint>(N))==JNI_OK;
    env->DeleteLocalRef(type);return bound && !env->ExceptionCheck();
}
}  // namespace

bool AndroDosRegisterCameraHost(JNIEnv* env) {
    if(!bind(env,"android/hardware/camera2/utils/SurfaceUtils",surface_methods) || !bind(env,"android/media/CamcorderProfile",camcorder_methods) ||
        !bind(env,"android/media/CameraProfile",quality_methods))return false;
    // The host's classes are not there in the Framework's own probes.
    jclass host=env->FindClass("com/androdos/host/HostCamera");if(!host){env->ExceptionClear();return true;}
    env->DeleteLocalRef(host);
    return bind(env,"com/androdos/host/HostCamera",host_methods);
}
