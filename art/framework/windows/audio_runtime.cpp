// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): registration of the original audio JNI
// (frameworks/base core/jni android_media_AudioTrack.cpp and
// android_media_AudioAttributes.cpp, windows-audio-jni.patch) and the host
// subset of android.media.AudioSystem natives that apps reach through
// AudioManager without the audio service: its framework capabilities
// (static initializer), the output's rate, period and
// latency (AudioManager.getProperty), stream activity (isMusicActive),
// session ids, master volume/mute and the AudioFlinger check. Answers come
// from the host audio server (audio_flinger.cpp). AudioProductStrategy's list
// and AudioPortEventHandler's callback answer as without an audio policy
// service (below), and so do its device port and patch lists. The other
// AudioSystem natives (policy, effects, recording) are not registered:
// calling one fails loudly with UnsatisfiedLinkError. See
// art/framework/MEDIA-HOST.md.
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <atomic>
#include <cstdio>
#include <media/AudioSystem.h>
#include "audio_host.h"

// Defined at global scope by the original JNI sources (as AndroidRuntime.cpp declares them).
int register_android_media_AudioAttributes(JNIEnv* env);
int register_android_media_AudioTrack(JNIEnv* env);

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
jboolean microphone_muted(JNIEnv*,jclass){return JNI_FALSE;}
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
    MAKE_JNI_NATIVE_METHOD("isMicrophoneMuted","()Z",microphone_muted),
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
// argument checks, then the status of AudioSystem::listAudioPorts (or
// listAudioPatches) without a policy service (NO_INIT), with generation 0
// written back as the original's exit path writes it. AudioManager's port
// cache then logs the failure and keeps no device ports (an app's
// AudioDeviceCallback sees none; Luanti registers one through SDL, matrix run
// 49369399500).
jint list_without_policy(JNIEnv* env,jobject list,jintArray generation,const char* what) {
    constexpr jint kAudioJavaBadValue=-2,kAudioJavaError=-1,kAudioJavaNoInit=-5;
    if(!list)return kAudioJavaBadValue;
    jclass type=env->FindClass("java/util/ArrayList");if(!type)return kAudioJavaBadValue;
    const bool is_list=env->IsInstanceOf(list,type);env->DeleteLocalRef(type);
    if(!is_list)return kAudioJavaBadValue;
    if(!generation || env->GetArrayLength(generation)!=1)return kAudioJavaBadValue;
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true)){std::fprintf(stderr,"ANDRODOS_AUDIO_POLICY %s=no-init (no audio policy service)\n",what);std::fflush(stderr);}
    jint* value=env->GetIntArrayElements(generation,nullptr);
    if(!value)return kAudioJavaError;
    value[0]=0;env->ReleaseIntArrayElements(generation,value,0);
    return kAudioJavaNoInit;
}
jint list_audio_ports(JNIEnv* env,jclass,jobject ports,jintArray generation){return list_without_policy(env,ports,generation,"listAudioPorts");}
jint list_audio_patches(JNIEnv* env,jclass,jobject patches,jintArray generation){return list_without_policy(env,patches,generation,"listAudioPatches");}
JNINativeMethod audio_system_policy_methods[]={
    MAKE_JNI_NATIVE_METHOD("listAudioPorts","(Ljava/util/ArrayList;[I)I",list_audio_ports),
    MAKE_JNI_NATIVE_METHOD("listAudioPatches","(Ljava/util/ArrayList;[I)I",list_audio_patches),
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
bool register_class(JNIEnv* env,const char* name,const JNINativeMethod* methods,jint count) {
    jclass type=env->FindClass(name);if(!type)return false;
    const bool bound=env->RegisterNatives(type,methods,count)==JNI_OK;
    env->DeleteLocalRef(type);
    return bound && !env->ExceptionCheck();
}
}  // namespace

// For the host AudioTrack's callback thread (it may call Java).
JavaVM* AndroDosAudioJavaVm(){return audio_vm.load(std::memory_order_acquire);}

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
       !register_class(env,"android/media/audiopolicy/AudioProductStrategy",audio_product_strategy_methods,
                       sizeof(audio_product_strategy_methods)/sizeof(audio_product_strategy_methods[0])) ||
       !register_class(env,"android/media/AudioPortEventHandler",audio_port_event_handler_methods,
                       sizeof(audio_port_event_handler_methods)/sizeof(audio_port_event_handler_methods[0])))return false;
    if(register_android_media_AudioAttributes(env)<0 || env->ExceptionCheck())return false;
    return register_android_media_AudioTrack(env)>=0 && !env->ExceptionCheck();
}

// libaudioeffect_jni.so's JNI_OnLoad (stub/media_jni_stub.cpp) forwards here.
extern "C" __declspec(dllexport) jint AndroDosAudioEffectOnLoad(JavaVM* vm) {
    JNIEnv* env=nullptr;
    if(vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_4)!=JNI_OK)return -1;
    std::fprintf(stderr,"ANDRODOS_MEDIA_JNI library=audioeffect_jni\n");std::fflush(stderr);
    if(!register_class(env,"android/media/audiofx/AudioEffect",audio_effect_methods,
                       sizeof(audio_effect_methods)/sizeof(audio_effect_methods[0])))return -1;
    return JNI_VERSION_1_4;
}
