// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): registration of the original audio JNI
// (frameworks/base core/jni android_media_AudioTrack.cpp,
// android_media_AudioRecord.cpp and android_media_AudioAttributes.cpp,
// windows-audio-jni.patch) and the host
// subset of android.media.AudioSystem natives that apps reach through
// AudioManager without the audio service: its framework capabilities
// (static initializer), the output's rate, period and
// latency (AudioManager.getProperty), stream activity (isMusicActive),
// session ids, master volume/mute and the AudioFlinger check. Answers come
// from the host audio server (audio_flinger.cpp). AudioProductStrategy's list
// and AudioPortEventHandler's callback answer as without an audio policy
// service (below). The device port list holds the PC's microphone while there
// is one. What only the audio service calls (policy, routing) is not registered:
// art/framework/natives-allowed.json lists it. See art/framework/MEDIA-HOST.md.
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <initializer_list>
#include <media/AudioSystem.h>
#include "absent_natives.h"
#include "android_media_AudioFormat.h"
#include "audio_host.h"
#include "microphone_client.h"

// Defined at global scope by the original JNI sources (as AndroidRuntime.cpp declares them).
int register_android_media_AudioAttributes(JNIEnv* env);
int register_android_media_AudioTrack(JNIEnv* env);
int register_android_media_AudioRecord(JNIEnv* env);

namespace {
std::atomic<JavaVM*> audio_vm{nullptr};

jint primary_output_sampling_rate(JNIEnv*,jclass) {
    uint32_t rate=0;android::AudioSystem::getOutputSamplingRate(&rate,AUDIO_STREAM_MUSIC);return static_cast<jint>(rate);
}
jint primary_output_frame_count(JNIEnv*,jclass) {
    size_t frames=0;android::AudioSystem::getOutputFrameCount(&frames,AUDIO_STREAM_MUSIC);return static_cast<jint>(frames);
}
jint output_latency(JNIEnv*,jclass,jint stream) {
    uint32_t latency=0;android::AudioSystem::getOutputLatency(&latency,static_cast<audio_stream_type_t>(stream));return static_cast<jint>(latency);
}
jboolean stream_active(JNIEnv*,jclass,jint stream,jint inPastMs) {
    bool state=false;
    android::AudioSystem::isStreamActive(static_cast<audio_stream_type_t>(stream),&state,static_cast<uint32_t>(inPastMs));
    return state?JNI_TRUE:JNI_FALSE;
}
jboolean stream_active_remotely(JNIEnv*,jclass,jint,jint){return JNI_FALSE;}  // no remote submix
jint new_audio_session_id(JNIEnv*,jclass) {
    return static_cast<jint>(android::AudioSystem::newAudioUniqueId(AUDIO_UNIQUE_ID_USE_SESSION));
}
jfloat master_volume(JNIEnv*,jclass){return 1.0f;}   // Windows' own volume governs the device
jboolean master_mute(JNIEnv*,jclass){return JNI_FALSE;}
// A muted microphone records silence, as AudioFlinger's setMicMute makes it.
jint mute_microphone(JNIEnv*,jclass,jboolean on){androdos::microphone::set_muted(on);return 0;}
jboolean microphone_muted(JNIEnv*,jclass){return androdos::microphone::muted()?JNI_TRUE:JNI_FALSE;}
// AudioManager.getMicrophones: Windows does not describe a microphone as
// Android does; AudioManager then makes the answer from the device list.
jint microphones(JNIEnv*,jclass,jobject){return -3;}  // AudioManager.ERROR_INVALID_OPERATION
jint check_audio_flinger(JNIEnv*,jclass){return 0;}  // AudioSystem.AUDIO_STATUS_OK: the host server is in process
jint direct_playback_support(JNIEnv*,jclass,jobject,jobject){return 0;}  // DIRECT_NOT_SUPPORTED

// AudioSystem's framework capabilities, read by its static initializer
// (OUT_CHANNEL_COUNT_MAX, SAMPLE_RATE_HZ_MAX/MIN): the values the original
// android_media_AudioSystem.cpp returns.
jint max_channel_count(JNIEnv*,jclass){return FCC_LIMIT;}
jint max_sample_rate(JNIEnv*,jclass){return SAMPLE_RATE_HZ_MAX;}
jint min_sample_rate(JNIEnv*,jclass){return SAMPLE_RATE_HZ_MIN;}

JNINativeMethod audio_system_methods[]={
    MAKE_JNI_NATIVE_METHOD("native_getMaxChannelCount","()I",max_channel_count),
    MAKE_JNI_NATIVE_METHOD("native_getMaxSampleRate","()I",max_sample_rate),
    MAKE_JNI_NATIVE_METHOD("native_getMinSampleRate","()I",min_sample_rate),
    MAKE_JNI_NATIVE_METHOD("getPrimaryOutputSamplingRate","()I",primary_output_sampling_rate),
    MAKE_JNI_NATIVE_METHOD("getPrimaryOutputFrameCount","()I",primary_output_frame_count),
    MAKE_JNI_NATIVE_METHOD("getOutputLatency","(I)I",output_latency),
    MAKE_JNI_NATIVE_METHOD("isStreamActive","(II)Z",stream_active),
    MAKE_JNI_NATIVE_METHOD("isStreamActiveRemotely","(II)Z",stream_active_remotely),
    MAKE_JNI_NATIVE_METHOD("newAudioSessionId","()I",new_audio_session_id),
    MAKE_JNI_NATIVE_METHOD("getMasterVolume","()F",master_volume),
    MAKE_JNI_NATIVE_METHOD("getMasterMute","()Z",master_mute),
    MAKE_JNI_NATIVE_METHOD("muteMicrophone","(Z)I",mute_microphone),
    MAKE_JNI_NATIVE_METHOD("isMicrophoneMuted","()Z",microphone_muted),
    MAKE_JNI_NATIVE_METHOD("getMicrophones","(Ljava/util/ArrayList;)I",microphones),
    MAKE_JNI_NATIVE_METHOD("checkAudioFlinger","()I",check_audio_flinger),
    MAKE_JNI_NATIVE_METHOD("getDirectPlaybackSupport","(Landroid/media/AudioFormat;Landroid/media/AudioAttributes;)I",direct_playback_support),
};
// No audio policy service runs in the host (devices, routing and volume are
// Windows'): the natives that ask it answer as the original JNI does when
// the service does not answer.
// android_media_AudioProductStrategies.cpp
// listAudioProductStrategies: the same argument checks, then the status of
// AudioSystem::listAudioProductStrategies without a policy service (NO_INIT),
// so AudioProductStrategy logs the failure and keeps an empty list
// (AudioAttributes then maps legacy stream types itself).
jint list_audio_product_strategies(JNIEnv* env,jclass,jobject strategies) {
    constexpr jint kAudioJavaBadValue=-2,kAudioJavaNoInit=-5;
    if(!strategies)return kAudioJavaBadValue;
    jclass list=env->FindClass("java/util/ArrayList");if(!list)return kAudioJavaBadValue;
    const bool is_list=env->IsInstanceOf(strategies,list);env->DeleteLocalRef(list);
    if(!is_list)return kAudioJavaBadValue;
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true)){std::fprintf(stderr,"ANDRODOS_AUDIO_POLICY listAudioProductStrategies=no-init (no audio policy service)\n");std::fflush(stderr);}
    return kAudioJavaNoInit;
}
// android_media_AudioSystem.cpp listAudioPorts and listAudioPatches: the same
// argument checks. With a microphone the ports are that one input: a
// built-in microphone without a name, because which one it is stays with
// Windows (its default device, which may change while an app records).
// Without one the answer is the status of AudioSystem::listAudioPorts without
// a policy service (NO_INIT): AudioManager's port cache logs the failure and
// keeps no device ports (an app's AudioDeviceCallback sees none; Luanti
// registers one through SDL, matrix run 49369399500). The output is not
// listed yet. The generation stays 0, AudioManager's AUDIOPORT_GENERATION_INIT:
// it lists again every time and so sees a microphone come and go.
constexpr jint kDeviceInBuiltinMic=static_cast<jint>(0x80000004);  // AudioSystem.DEVICE_IN_BUILTIN_MIC
bool add_microphone(JNIEnv* env,jobject list) {
    env->PushLocalFrame(16);
    const auto ints=[&](std::initializer_list<jint> values){
        jintArray array=env->NewIntArray(static_cast<jsize>(values.size()));
        if(array)env->SetIntArrayRegion(array,0,static_cast<jsize>(values.size()),values.begin());
        return array;
    };
    bool added=false;
    jclass handle_type=env->FindClass("android/media/AudioHandle"),port_type=handle_type?env->FindClass("android/media/AudioDevicePort"):nullptr;
    jclass gain_type=port_type?env->FindClass("android/media/AudioGain"):nullptr,list_type=gain_type?env->FindClass("java/util/ArrayList"):nullptr;
    if(list_type){
        jmethodID make_handle=env->GetMethodID(handle_type,"<init>","(I)V");
        jmethodID make_port=make_handle?env->GetMethodID(port_type,"<init>",
            "(Landroid/media/AudioHandle;Ljava/lang/String;[I[I[I[I[Landroid/media/AudioGain;ILjava/lang/String;[I[I)V"):nullptr;
        jmethodID add=make_port?env->GetMethodID(list_type,"add","(Ljava/lang/Object;)Z"):nullptr;
        jobject handle=add?env->NewObject(handle_type,make_handle,static_cast<jint>(androdos::microphone::kDeviceId)):nullptr;
        // AudioFormat.CHANNEL_IN_MONO and CHANNEL_IN_STEREO, ENCODING_PCM_16BIT and ENCODING_PCM_FLOAT.
        jobject port=handle?env->NewObject(port_type,make_port,handle,env->NewStringUTF(""),ints({8000,16000,22050,24000,32000,44100,48000}),
                                           ints({16,12}),ints({}),ints({2,4}),env->NewObjectArray(0,gain_type,nullptr),kDeviceInBuiltinMic,
                                           env->NewStringUTF(""),ints({}),ints({})):nullptr;
        added=port && !env->ExceptionCheck() && env->CallBooleanMethod(list,add,port);
    }
    env->PopLocalFrame(nullptr);
    return added && !env->ExceptionCheck();
}
jint list_ports(JNIEnv* env,jobject list,jintArray generation,bool ports) {
    constexpr jint kAudioJavaSuccess=0,kAudioJavaBadValue=-2,kAudioJavaError=-1,kAudioJavaNoInit=-5;
    if(!list)return kAudioJavaBadValue;
    jclass type=env->FindClass("java/util/ArrayList");if(!type)return kAudioJavaBadValue;
    const bool is_list=env->IsInstanceOf(list,type);env->DeleteLocalRef(type);
    if(!is_list)return kAudioJavaBadValue;
    if(!generation || env->GetArrayLength(generation)!=1)return kAudioJavaBadValue;
    const bool present=androdos::microphone::present();
    static std::atomic<int> logged{-1};
    if(logged.exchange(present?1:0)!=(present?1:0)){
        std::fprintf(stderr,"ANDRODOS_AUDIO_POLICY listAudioPorts=%s\n",present?"microphone":"no-init (no audio policy service)");std::fflush(stderr);
    }
    const jint first=0;env->SetIntArrayRegion(generation,0,1,&first);
    if(!present)return kAudioJavaNoInit;
    return !ports || add_microphone(env,list) ? kAudioJavaSuccess : kAudioJavaError;
}
jint list_audio_ports(JNIEnv* env,jclass,jobject ports,jintArray generation){return list_ports(env,ports,generation,true);}
jint list_audio_patches(JNIEnv* env,jclass,jobject patches,jintArray generation){return list_ports(env,patches,generation,false);}
JNINativeMethod audio_system_policy_methods[]={
    MAKE_JNI_NATIVE_METHOD("listAudioPorts","(Ljava/util/ArrayList;[I)I",list_audio_ports),
    MAKE_JNI_NATIVE_METHOD("listAudioPatches","(Ljava/util/ArrayList;[I)I",list_audio_patches),
};
// The other AudioSystem natives that public AudioManager and MediaCodec calls
// reach without the audio service: a PC with one output and no compressed
// offload, no haptic channels, no hardware A/V sync and no mixer to configure.
constexpr jint kDeviceOutSpeaker=2;
jint device_connection_state(JNIEnv*,jclass,jint device,jstring){return device==kDeviceOutSpeaker || device==kDeviceInBuiltinMic?1:0;}  // DEVICE_STATE_AVAILABLE
jstring no_parameters(JNIEnv* env,jclass,jstring){return env->NewStringUTF("");}  // an audio HAL's answer for keys it does not know
// frameworks/av services/audiopolicy: DEFAULT_DEVICE_CATEGORY_SPEAKER_VOLUME_CURVE
// and volIndexToDb, over the steps of the stream (AudioService.MAX_STREAM_VOLUME).
jfloat stream_volume_db(JNIEnv*,jclass,jint stream,jint index,jint) {
    constexpr jint steps[]={5,7,7,15,7,7,15,7,15,15,15,15};
    constexpr struct {jint at;jfloat db;} curve[]={{1,-58.f},{20,-40.f},{60,-17.f},{100,0.f}};
    if(stream<0 || stream>=static_cast<jint>(sizeof steps/sizeof steps[0]) || index<=0)return -758.f;  // VOLUME_MIN_DB
    const jint at=std::min<jint>(100,100*index/steps[stream]);
    if(at<curve[0].at)return -758.f;
    for(size_t i=1;i<sizeof curve/sizeof curve[0];++i)
        if(at<=curve[i].at)return curve[i-1].db+(curve[i].db-curve[i-1].db)*static_cast<jfloat>(at-curve[i-1].at)/static_cast<jfloat>(curve[i].at-curve[i-1].at);
    return 0.f;
}
JNINativeMethod audio_system_capability_methods[]={
    ADR_ANSWER("setParameters","(Ljava/lang/String;)I",0),
    MAKE_JNI_NATIVE_METHOD("getParameters","(Ljava/lang/String;)Ljava/lang/String;",no_parameters),
    MAKE_JNI_NATIVE_METHOD("getDeviceConnectionState","(ILjava/lang/String;)I",device_connection_state),
    ADR_ANSWER("getSupportedDeviceTypes","(ILandroid/util/IntArray;)I",-1),
    ADR_ANSWER("getAudioHwSyncForSession","(I)I",0),  // AUDIO_HW_SYNC_INVALID
    MAKE_JNI_NATIVE_METHOD("getStreamVolumeDB","(III)F",stream_volume_db),
    ADR_ANSWER("native_get_offload_support","(IIIII)I",0),  // OFFLOAD_NOT_SUPPORTED
    ADR_ANSWER("isHapticPlaybackSupported","()Z",JNI_FALSE),
    ADR_ANSWER("isUltrasoundSupported","()Z",JNI_FALSE),
    ADR_ANSWER("isCallScreeningModeSupported","()Z",JNI_FALSE),
    ADR_ANSWER("canBeSpatialized","(Landroid/media/AudioAttributes;Landroid/media/AudioFormat;[Landroid/media/AudioDeviceAttributes;)Z",JNI_FALSE),
    ADR_ANSWER("getDirectProfilesForAttributes","(Landroid/media/AudioAttributes;Ljava/util/ArrayList;)I",0),
    ADR_ANSWER("getSupportedMixerAttributes","(ILjava/util/List;)I",0),
    ADR_ANSWER("getPreferredMixerAttributes","(Landroid/media/AudioAttributes;ILjava/util/List;)I",0),
    ADR_ANSWER("getForceUse","(I)I",0),  // FORCE_NONE
};
JNINativeMethod audio_product_strategy_methods[]={
    MAKE_JNI_NATIVE_METHOD("native_list_audio_product_strategies","(Ljava/util/ArrayList;)I",list_audio_product_strategies),
};
// android_media_AudioSystem.cpp eventHandlerSetup/Finalize: the port
// callback is kept only when AudioSystem::addAudioPortCallback succeeds;
// without a policy service it does not, so no callback is set and
// finalizing has none to remove. AudioPortEventHandler's thread and handler
// stay as the Java code made them.
void event_handler_setup(JNIEnv*,jobject,jobject){}
void event_handler_finalize(JNIEnv*,jobject){}
JNINativeMethod audio_port_event_handler_methods[]={
    MAKE_JNI_NATIVE_METHOD("native_setup","(Ljava/lang/Object;)V",event_handler_setup),
    MAKE_JNI_NATIVE_METHOD("native_finalize","()V",event_handler_finalize),
};
// android_media_AudioEffect.cpp (libaudioeffect_jni, which
// System.loadLibrary("audioeffect_jni") loads for android.media.audiofx): the
// host has no audio effects engine (no effect libraries; Windows' audio
// pipeline applies none). An effect is created as AudioFlinger answers for an
// effect type the device does not have: BAD_VALUE, which the original JNI
// returns as AudioEffect.ERROR_BAD_VALUE (the constructor throws
// IllegalArgumentException "not supported"), and the effect queries list no
// effects. Just Player's LoudnessEnhancer failed with UnsatisfiedLinkError in
// AudioEffect's static initializer (matrix run 49607919329).
constexpr jint kAudioEffectErrorBadValue=-4;
void effect_init(JNIEnv*,jclass){}
jint effect_setup(JNIEnv*,jobject,jobject,jstring,jstring,jint,jint,jint,jstring,jintArray,jobjectArray,jobject,jboolean) {
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true)){std::fprintf(stderr,"ANDRODOS_AUDIO_EFFECT setup=bad-value (no audio effects engine)\n");std::fflush(stderr);}
    return kAudioEffectErrorBadValue;
}
void effect_finalize(JNIEnv*,jobject){}
void effect_release(JNIEnv*,jobject){}
jobjectArray no_effects(JNIEnv* env) {
    jclass descriptor=env->FindClass("android/media/audiofx/AudioEffect$Descriptor");if(!descriptor)return nullptr;
    jobjectArray result=env->NewObjectArray(0,descriptor,nullptr);env->DeleteLocalRef(descriptor);return result;
}
jobjectArray effect_query_effects(JNIEnv* env,jclass){return no_effects(env);}
jobjectArray effect_query_pre_processing(JNIEnv* env,jclass,jint){return no_effects(env);}
JNINativeMethod audio_effect_methods[]={
    MAKE_JNI_NATIVE_METHOD("native_init","()V",effect_init),
    MAKE_JNI_NATIVE_METHOD("native_setup","(Ljava/lang/Object;Ljava/lang/String;Ljava/lang/String;IIILjava/lang/String;[I[Ljava/lang/Object;Landroid/os/Parcel;Z)I",effect_setup),
    MAKE_JNI_NATIVE_METHOD("native_finalize","()V",effect_finalize),
    MAKE_JNI_NATIVE_METHOD("native_release","()V",effect_release),
    MAKE_JNI_NATIVE_METHOD("native_query_effects","()[Ljava/lang/Object;",effect_query_effects),
    MAKE_JNI_NATIVE_METHOD("native_query_pre_processing","(I)[Ljava/lang/Object;",effect_query_pre_processing),
};
// android.media.audiofx.Visualizer, of the same library: an effect too, so its
// constructor throws UnsupportedOperationException ("Effect library not loaded").
jintArray visualizer_range(JNIEnv* env,jclass) {
    const jint range[2]={128,1024};  // libmedia Visualizer.h VISUALIZER_CAPTURE_SIZE_MIN, MAX
    jintArray result=env->NewIntArray(2);if(result)env->SetIntArrayRegion(result,0,2,range);
    return result;
}
JNINativeMethod visualizer_methods[]={
    ADR_ANSWER("native_init","()V",0),
    ADR_ANSWER("native_setup","(Ljava/lang/Object;I[ILandroid/os/Parcel;)I",-5),  // ERROR_INVALID_OPERATION
    ADR_ANSWER("native_finalize","()V",0),
    ADR_ANSWER("native_release","()V",0),
    MAKE_JNI_NATIVE_METHOD("getCaptureSizeRange","()[I",visualizer_range),
    ADR_ANSWER("getMaxCaptureRate","()I",20000),
};
// com.androdos.host.HostMicrophone: what the app may do and what it is told
// about its recordings. Absent in probes that load no host jar.
struct HostMicrophone {jclass type=nullptr;jmethodID allowed=nullptr,recording=nullptr;} host_microphone;
jboolean microphone_present(JNIEnv*,jclass){return androdos::microphone::present()?JNI_TRUE:JNI_FALSE;}
JNINativeMethod host_microphone_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativePresent","()Z",microphone_present),
};
bool register_host_microphone(JNIEnv* env) {
    androdos::microphone::prepare();
    jclass type=env->FindClass("com/androdos/host/HostMicrophone");
    if(!type){env->ExceptionClear();return true;}
    if(env->RegisterNatives(type,host_microphone_methods,1)!=JNI_OK)return false;
    host_microphone.allowed=env->GetStaticMethodID(type,"allowed","()Z");
    host_microphone.recording=host_microphone.allowed?env->GetStaticMethodID(type,"recording","(IIIIIIZ)V"):nullptr;
    if(host_microphone.recording)host_microphone.type=static_cast<jclass>(env->NewGlobalRef(type));
    env->DeleteLocalRef(type);
    return host_microphone.type && !env->ExceptionCheck();
}
// The calling thread's JNIEnv; a native thread of the app is attached for the call.
class Attached {
public:
    Attached() {
        vm=audio_vm.load(std::memory_order_acquire);
        if(!vm || vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)==JNI_OK)return;
        JavaVMAttachArgs args{JNI_VERSION_1_6,const_cast<char*>("AudioRecord"),nullptr};
        attached=vm->AttachCurrentThreadAsDaemon(&env,&args)==JNI_OK;
        if(!attached)env=nullptr;
    }
    ~Attached(){if(attached)vm->DetachCurrentThread();}
    Attached(const Attached&)=delete;
    Attached& operator=(const Attached&)=delete;
    JNIEnv* env=nullptr;
private:
    JavaVM* vm=nullptr;
    bool attached=false;
};
bool register_class(JNIEnv* env,const char* name,const JNINativeMethod* methods,jint count) {
    jclass type=env->FindClass(name);if(!type)return false;
    const bool bound=env->RegisterNatives(type,methods,count)==JNI_OK;
    env->DeleteLocalRef(type);
    return bound && !env->ExceptionCheck();
}
}  // namespace

// For the host AudioTrack's callback thread (it may call Java).
JavaVM* AndroDosAudioJavaVm(){return audio_vm.load(std::memory_order_acquire);}

// For the host AudioRecord (audio_record.cpp): the app's permission and the
// user's decision (HostMicrophone.allowed), and a recording that starts or stops.
bool AndroDosMicrophoneAllowed() {
    Attached thread;
    if(!thread.env || !host_microphone.type || thread.env->ExceptionCheck())return false;
    const bool allowed=thread.env->CallStaticBooleanMethod(host_microphone.type,host_microphone.allowed);
    if(!thread.env->ExceptionCheck())return allowed;
    thread.env->ExceptionDescribe();thread.env->ExceptionClear();
    return false;
}
void AndroDosRecordingChanged(int port,int session,int source,int rate,int channels,int format,bool active) {
    Attached thread;
    if(!thread.env || !host_microphone.type || thread.env->ExceptionCheck())return;
    thread.env->CallStaticVoidMethod(host_microphone.type,host_microphone.recording,static_cast<jint>(port),static_cast<jint>(session),
                                     static_cast<jint>(source),static_cast<jint>(rate),static_cast<jint>(channels),audioFormatFromNative(static_cast<audio_format_t>(format)),
                                     static_cast<jint>(active));
    if(thread.env->ExceptionCheck()){thread.env->ExceptionDescribe();thread.env->ExceptionClear();}
}

bool AndroDosRegisterAudio(JNIEnv* env) {
    JavaVM* vm=nullptr;if(env->GetJavaVM(&vm)!=JNI_OK || !vm)return false;
    audio_vm.store(vm,std::memory_order_release);
    // AudioSystem first: AudioTrack and AudioManager initialize it.
    jclass type=env->FindClass("android/media/AudioSystem");if(!type)return false;
    const bool bound=env->RegisterNatives(type,audio_system_methods,sizeof(audio_system_methods)/sizeof(audio_system_methods[0]))==JNI_OK;
    env->DeleteLocalRef(type);
    if(!bound || env->ExceptionCheck())return false;
    if(!register_class(env,"android/media/AudioSystem",audio_system_policy_methods,
                       sizeof(audio_system_policy_methods)/sizeof(audio_system_policy_methods[0])) ||
       !register_class(env,"android/media/AudioSystem",audio_system_capability_methods,
                       sizeof(audio_system_capability_methods)/sizeof(audio_system_capability_methods[0])) ||
       !register_class(env,"android/media/audiopolicy/AudioProductStrategy",audio_product_strategy_methods,
                       sizeof(audio_product_strategy_methods)/sizeof(audio_product_strategy_methods[0])) ||
       !register_class(env,"android/media/AudioPortEventHandler",audio_port_event_handler_methods,
                       sizeof(audio_port_event_handler_methods)/sizeof(audio_port_event_handler_methods[0])) ||
       !register_host_microphone(env))return false;
    if(register_android_media_AudioAttributes(env)<0 || env->ExceptionCheck())return false;
    if(register_android_media_AudioRecord(env)<0 || env->ExceptionCheck())return false;
    return register_android_media_AudioTrack(env)>=0 && !env->ExceptionCheck();
}

// libaudioeffect_jni.so's JNI_OnLoad (stub/media_jni_stub.cpp) forwards here.
extern "C" __declspec(dllexport) jint AndroDosAudioEffectOnLoad(JavaVM* vm) {
    JNIEnv* env=nullptr;
    if(vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_4)!=JNI_OK)return -1;
    std::fprintf(stderr,"ANDRODOS_MEDIA_JNI library=audioeffect_jni\n");std::fflush(stderr);
    if(!register_class(env,"android/media/audiofx/AudioEffect",audio_effect_methods,
                       sizeof(audio_effect_methods)/sizeof(audio_effect_methods[0])) ||
       !register_class(env,"android/media/audiofx/Visualizer",visualizer_methods,
                       sizeof(visualizer_methods)/sizeof(visualizer_methods[0])))return -1;
    return JNI_VERSION_1_4;
}
