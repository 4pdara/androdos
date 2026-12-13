// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Parts follow frameworks/av media/libaudioclient/AudioTrack.cpp and
// AudioSystem.cpp (Copyright 2007-2008 The Android Open Source Project,
// Apache License 2.0): the states and their transitions, getPosition() being 0
// once stopped or flushed, the marker and periodic-position rules of
// processAudioBuffer(), setLoop/setPosition/reload preconditions and the
// minimum frame count.
//
// AndroDos (Windows): the host AudioTrack behind the original
// android_media_AudioTrack.cpp JNI (media/AudioTrack.h in this directory's
// media/ stand-ins). Where libaudioclient creates an IAudioTrack in
// AudioFlinger and shares a control block with it, this AudioTrack creates a
// track in the in-process host audio server (audio_flinger.cpp) and shares a
// TrackShared with it. See art/framework/MEDIA-HOST.md.
#include <windows.h>
#include <jni.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <media/AudioTrack.h>
#include <binder/MemoryHeapBase.h>
#include "android_media_MediaMetricsJNI.h"
#include "audio_host.h"

JavaVM* AndroDosAudioJavaVm();

using androdos::audio::TrackShared;

namespace android {

namespace {
std::atomic<int32_t> next_unique_id{1};
// AudioPolicyManager's usage -> stream mapping for the streams apps can see.
audio_stream_type_t streamForUsage(audio_usage_t usage) {
    switch(usage){
    case AUDIO_USAGE_VOICE_COMMUNICATION:return AUDIO_STREAM_VOICE_CALL;
    case AUDIO_USAGE_VOICE_COMMUNICATION_SIGNALLING:return AUDIO_STREAM_DTMF;
    case AUDIO_USAGE_ALARM:return AUDIO_STREAM_ALARM;
    case AUDIO_USAGE_NOTIFICATION_TELEPHONY_RINGTONE:return AUDIO_STREAM_RING;
    case AUDIO_USAGE_NOTIFICATION:case AUDIO_USAGE_NOTIFICATION_EVENT:return AUDIO_STREAM_NOTIFICATION;
    case AUDIO_USAGE_ASSISTANCE_ACCESSIBILITY:return AUDIO_STREAM_ACCESSIBILITY;
    case AUDIO_USAGE_ASSISTANCE_SONIFICATION:return AUDIO_STREAM_SYSTEM;
    default:return AUDIO_STREAM_MUSIC;
    }
}
bool supportedFormat(audio_format_t format) {
    return androdos::audio::bytesPerSample(format)!=0;
}
}  // namespace

// ---------------------------------------------------------------- AudioSystem
status_t AudioSystem::getOutputSamplingRate(uint32_t* samplingRate,audio_stream_type_t) {
    if(!samplingRate)return BAD_VALUE;
    *samplingRate=androdos::audio::kOutputRate;return NO_ERROR;
}
status_t AudioSystem::getOutputFrameCount(size_t* frameCount,audio_stream_type_t) {
    if(!frameCount)return BAD_VALUE;
    *frameCount=androdos::audio::kOutputPeriodFrames;return NO_ERROR;
}
status_t AudioSystem::getOutputLatency(uint32_t* latency,audio_stream_type_t) {
    if(!latency)return BAD_VALUE;
    *latency=androdos::audio::kOutputLatencyMs;return NO_ERROR;
}
size_t AudioSystem::calculateMinFrameCount(uint32_t afLatencyMs,uint32_t afFrameCount,uint32_t afSampleRate,
                                           uint32_t sampleRate,float speed) {
    // Ensure that buffer depth covers at least audio hardware latency (AudioSystem.cpp).
    uint32_t minBufCount=afLatencyMs/((1000*afFrameCount)/afSampleRate);
    if(minBufCount<2)minBufCount=2;
    return minBufCount*sourceFramesNeededWithTimestretch(sampleRate,afFrameCount,afSampleRate,speed);
}
audio_unique_id_t AudioSystem::newAudioUniqueId(audio_unique_id_use_t use) {
    // Unique ids carry their use in the low bits, as AudioFlinger makes them.
    const int32_t base=next_unique_id.fetch_add(1);
    return static_cast<audio_unique_id_t>((base*AUDIO_UNIQUE_ID_USE_MAX)|use);
}
status_t AudioSystem::isStreamActive(audio_stream_type_t stream,bool* state,uint32_t) {
    if(!state)return BAD_VALUE;
    *state=androdos::audio::streamActive(stream);return NO_ERROR;
}

// ---------------------------------------------------------------- memory
MemoryHeapBase::MemoryHeapBase(size_t size,uint32_t,const char*) {
    mBase=size?std::calloc(1,size):nullptr;
    mSize=mBase?size:0;
}
MemoryHeapBase::~MemoryHeapBase(){std::free(mBase);}

// ---------------------------------------------------------------- metrics
jobject MediaMetricsJNI::writeMetricsToBundle(JNIEnv* env,mediametrics::Item* item,jobject bundle) {
    jclass type=env->FindClass("android/os/PersistableBundle");if(!type)return nullptr;
    if(!bundle){
        jmethodID constructor=env->GetMethodID(type,"<init>","()V");
        bundle=constructor?env->NewObject(type,constructor):nullptr;
        if(!bundle){env->DeleteLocalRef(type);return nullptr;}
    }
    jmethodID putInt=env->GetMethodID(type,"putInt","(Ljava/lang/String;I)V");
    jmethodID putLong=env->GetMethodID(type,"putLong","(Ljava/lang/String;J)V");
    jmethodID putDouble=env->GetMethodID(type,"putDouble","(Ljava/lang/String;D)V");
    jmethodID putString=env->GetMethodID(type,"putString","(Ljava/lang/String;Ljava/lang/String;)V");
    auto key=[&](const std::string& name){return env->NewStringUTF(name.c_str());};
    if(putString)env->CallVoidMethod(bundle,putString,key("__key"),key(item->getKey()));
    for(auto& [name,value]:item->ints())if(putInt)env->CallVoidMethod(bundle,putInt,key(name),static_cast<jint>(value));
    for(auto& [name,value]:item->longs())if(putLong)env->CallVoidMethod(bundle,putLong,key(name),static_cast<jlong>(value));
    for(auto& [name,value]:item->doubles())if(putDouble)env->CallVoidMethod(bundle,putDouble,key(name),static_cast<jdouble>(value));
    for(auto& [name,value]:item->strings())if(putString)env->CallVoidMethod(bundle,putString,key(name),key(value));
    env->DeleteLocalRef(type);
    return bundle;
}

// ---------------------------------------------------------------- AudioTrack
status_t AudioTrack::getMinFrameCount(size_t* frameCount,audio_stream_type_t streamType,uint32_t sampleRate) {
    if(frameCount==nullptr)return BAD_VALUE;
    uint32_t afSampleRate;size_t afFrameCount;uint32_t afLatency;
    status_t status=AudioSystem::getOutputSamplingRate(&afSampleRate,streamType);
    if(status==NO_ERROR)status=AudioSystem::getOutputFrameCount(&afFrameCount,streamType);
    if(status==NO_ERROR)status=AudioSystem::getOutputLatency(&afLatency,streamType);
    if(status!=NO_ERROR)return status;
    *frameCount=AudioSystem::calculateMinFrameCount(afLatency,afFrameCount,afSampleRate,sampleRate,1.0f);
    return *frameCount==0 ? BAD_VALUE : NO_ERROR;
}

bool AudioTrack::isDirectOutputSupported(const audio_config_base_t&,const audio_attributes_t&) {
    return false;  // one mixed output; no direct or offloaded playback
}

AudioTrack::AudioTrack(const AttributionSourceState& attributionSource) : mAttributionSource(attributionSource) {}

AudioTrack::AudioTrack(audio_stream_type_t streamType, uint32_t sampleRate, audio_format_t format, audio_channel_mask_t channelMask,
                       const sp<IMemory>& sharedBuffer, audio_output_flags_t flags, const wp<IAudioTrackCallback>& callback,
                       int32_t notificationFrames, audio_session_t sessionId, transfer_type transferType,
                       const audio_offload_info_t* offloadInfo, const AttributionSourceState& attributionSource,
                       const audio_attributes_t* pAttributes, bool doNotReconnect, float maxRequiredSpeed)
    : mAttributionSource(attributionSource) {
    mStatus=set(streamType,sampleRate,format,channelMask,0,flags,callback,notificationFrames,sharedBuffer,false,sessionId,transferType,
                offloadInfo,attributionSource,pAttributes,doNotReconnect,maxRequiredSpeed);
}

AudioTrack::~AudioTrack() {
    stopCallbacks();
    if(mShared){
        {std::lock_guard<std::mutex> g(mShared->lock);if(mShared->state!=TrackShared::STOPPED)mShared->state=TrackShared::STOPPED;}
        androdos::audio::releaseTrack(mShared);
    }
}

status_t AudioTrack::set(audio_stream_type_t streamType,uint32_t sampleRate,audio_format_t format,
                         audio_channel_mask_t channelMask,size_t frameCount,audio_output_flags_t flags,
                         const wp<IAudioTrackCallback>& callback,int32_t,const sp<IMemory>& sharedBuffer,
                         bool threadCanCallJava,audio_session_t sessionId,transfer_type transferType,
                         const audio_offload_info_t* offloadInfo,const AttributionSourceState& attributionSource,
                         const audio_attributes_t* pAttributes,bool,float maxRequiredSpeed,
                         audio_port_handle_t selectedDeviceId) {
    std::lock_guard<std::mutex> l(mLock);
    if(mShared)return INVALID_OPERATION;  // set() only once
    mAttributionSource=attributionSource;
    // Transfer type, as libaudioclient resolves it.
    switch(transferType){
    case TRANSFER_DEFAULT:
        transferType=sharedBuffer!=0 ? TRANSFER_SHARED : TRANSFER_SYNC;
        break;
    case TRANSFER_SYNC:case TRANSFER_SYNC_NOTIF_CALLBACK:
        if(sharedBuffer!=0)return BAD_VALUE;
        break;
    case TRANSFER_SHARED:
        if(sharedBuffer==0)return BAD_VALUE;
        break;
    default:
        return BAD_VALUE;  // callback-driven (pull) tracks: not offered by the Java API
    }
    mTransfer=transferType;
    // Compressed, offloaded and direct playback need a hardware decoder or HAL stream.
    if(offloadInfo!=nullptr || (flags&(AUDIO_OUTPUT_FLAG_COMPRESS_OFFLOAD|AUDIO_OUTPUT_FLAG_DIRECT|AUDIO_OUTPUT_FLAG_HW_AV_SYNC))!=0)
        return BAD_VALUE;
    if(pAttributes==nullptr){
        if(uint32_t(streamType)>=AUDIO_STREAM_PUBLIC_CNT && streamType!=AUDIO_STREAM_DEFAULT)return BAD_VALUE;
        mStreamType=streamType==AUDIO_STREAM_DEFAULT ? AUDIO_STREAM_MUSIC : streamType;
        mAttributes=AUDIO_ATTRIBUTES_INITIALIZER;
    }else{
        mAttributes=*pAttributes;
        mStreamType=streamForUsage(mAttributes.usage);
    }
    if(format==AUDIO_FORMAT_DEFAULT)format=AUDIO_FORMAT_PCM_16_BIT;
    if(!audio_is_valid_format(format) || !supportedFormat(format))return BAD_VALUE;
    if(!audio_is_output_channel(channelMask))return BAD_VALUE;
    const uint32_t channelCount=audio_channel_count_from_out_mask(channelMask);
    if(channelCount==0 || channelCount>FCC_LIMIT)return BAD_VALUE;
    if(sampleRate==0)sampleRate=androdos::audio::kOutputRate;
    // Resampler limits (AudioResamplerPublic.h), as AudioFlinger checks them.
    if(sampleRate>androdos::audio::kOutputRate*AUDIO_RESAMPLER_DOWN_RATIO_MAX)return BAD_VALUE;
    mFormat=format;mChannelMask=channelMask;mChannelCount=channelCount;
    mFrameSize=channelCount*audio_bytes_per_sample(format);
    mSampleRate=mOriginalSampleRate=sampleRate;
    mFlags=flags;mSelectedDeviceId=selectedDeviceId;
    if(sharedBuffer!=0){
        if(sharedBuffer->unsecurePointer()==nullptr || sharedBuffer->size()<mFrameSize)return BAD_VALUE;
        frameCount=sharedBuffer->size()/mFrameSize;
    }else{
        size_t minFrameCount=0;
        const float speed=std::max(1.0f,maxRequiredSpeed);
        uint32_t afRate=0;size_t afFrames=0;uint32_t afLatency=0;
        AudioSystem::getOutputSamplingRate(&afRate,mStreamType);AudioSystem::getOutputFrameCount(&afFrames,mStreamType);
        AudioSystem::getOutputLatency(&afLatency,mStreamType);
        minFrameCount=AudioSystem::calculateMinFrameCount(afLatency,afFrames,afRate,sampleRate,speed);
        // AudioFlinger raises a too-small request for a normal mixer track.
        if(frameCount<minFrameCount)frameCount=minFrameCount;
    }
    mSharedBuffer=sharedBuffer;
    mFrameCount=mBufferSizeInFrames=mStartThresholdInFrames=frameCount;
    mSessionId=sessionId==AUDIO_SESSION_ALLOCATE ? static_cast<audio_session_t>(AudioSystem::newAudioUniqueId(AUDIO_UNIQUE_ID_USE_SESSION)) : sessionId;
    mPortId=static_cast<audio_port_handle_t>(AudioSystem::newAudioUniqueId(AUDIO_UNIQUE_ID_USE_PATCH));
    mShared=androdos::audio::createTrack(mStreamType,mFormat,mChannelCount,mSampleRate,mFrameCount,
                                         sharedBuffer!=0 ? sharedBuffer->unsecurePointer() : nullptr);
    if(!mShared)return NO_INIT;
    mCallback=callback;
    mState=STATE_STOPPED;
    mStatus=NO_ERROR;
    if(callback!=nullptr){
        // libaudioclient's AudioTrackThread (created paused); it may call Java.
        mCallbackExit=false;mCallbackPaused=true;
        mCallbackThread=std::thread([this,threadCanCallJava]{
            JavaVM* vm=threadCanCallJava?AndroDosAudioJavaVm():nullptr;JNIEnv* env=nullptr;
            JavaVMAttachArgs args{JNI_VERSION_1_6,const_cast<char*>("AudioTrack"),nullptr};
            const bool attached=vm && vm->AttachCurrentThreadAsDaemon(&env,&args)==JNI_OK;
            callbackLoop();
            if(attached)vm->DetachCurrentThread();
        });
    }
    return NO_ERROR;
}

void AudioTrack::stopCallbacks() {
    {
        std::lock_guard<std::mutex> l(mLock);
        mCallbackExit=true;
    }
    mCallbackWake.notify_all();
    if(mCallbackThread.joinable() && mCallbackThread.get_id()!=std::this_thread::get_id())mCallbackThread.join();
    else if(mCallbackThread.joinable())mCallbackThread.detach();
}

void AudioTrack::wakeCallbacks(){++mCallbackKick;mCallbackWake.notify_all();}

uint32_t AudioTrack::updateAndGetPosition_l() {
    uint64_t consumed;
    {std::lock_guard<std::mutex> g(mShared->lock);consumed=mShared->consumed;}
    mPosition=static_cast<uint32_t>(consumed-mPositionBase);  // 32-bit wraparound, as Modulo<uint32_t>
    return mPosition;
}

// processAudioBuffer()'s marker and new-position notifications.
void AudioTrack::callbackLoop() {
    std::unique_lock<std::mutex> l(mLock);
    while(!mCallbackExit){
        const uint64_t kick=mCallbackKick;
        mCallbackWake.wait_for(l,std::chrono::milliseconds(10),[&]{return mCallbackExit || mCallbackKick!=kick;});
        if(mCallbackExit)break;
        if(mCallbackPaused)continue;
        sp<IAudioTrackCallback> callback=mCallback.promote();
        if(!callback){mCallback=nullptr;continue;}
        const uint32_t position=updateAndGetPosition_l();
        bool markerReached=false;const uint32_t markerPosition=mMarkerPosition;
        // uses 32 bit wraparound for comparison with position.
        if(!mMarkerReached && markerPosition>0 && int32_t(position-markerPosition)>=0){mMarkerReached=markerReached=true;}
        size_t newPosCount=0;uint32_t newPosition=mNewPosition;const uint32_t updatePeriod=mUpdatePeriod;
        if(updatePeriod>0 && int32_t(position-newPosition)>=0){
            newPosCount=((position-newPosition)/updatePeriod)+1;
            mNewPosition+=updatePeriod*newPosCount;
        }
        // A static buffer played to its end (no loop left): EVENT_BUFFER_END,
        // once per end, as processAudioBuffer() reports it.
        bool bufferEnd=false;
        if(mSharedBuffer!=0){
            std::lock_guard<std::mutex> g(mShared->lock);
            if(mShared->bufferEnd && !mBufferEndNotified){mBufferEndNotified=bufferEnd=true;}
            else if(!mShared->bufferEnd)mBufferEndNotified=false;
        }
        l.unlock();
        if(bufferEnd)callback->onBufferEnd();
        if(markerReached)callback->onMarker(markerPosition);
        while(newPosCount>0){callback->onNewPos(newPosition);newPosition+=updatePeriod;--newPosCount;}
        callback.clear();  // the last reference may go here: this thread can call Java
        l.lock();
    }
}

status_t AudioTrack::start() {
    std::lock_guard<std::mutex> l(mLock);
    if(mStatus!=NO_ERROR)return mStatus;
    if(mState==STATE_ACTIVE)return INVALID_OPERATION;
    const State previousState=mState;
    mState=previousState==STATE_PAUSED_STOPPING ? STATE_STOPPING : STATE_ACTIVE;
    {
        std::lock_guard<std::mutex> g(mShared->lock);
        if(previousState==STATE_STOPPED || previousState==STATE_FLUSHED){
            // reset current position as seen by client to 0
            mPositionBase=mShared->consumed;mPosition=0;mFramesWritten=0;mMarkerReached=false;
            mTimestampAfterNs=androdos::audio::monotonicNanos();  // need new server push for valid timestamp
            mShared->state=TrackShared::FILLING;
            mShared->bufferEnd=false;
        }else if(mShared->state==TrackShared::PAUSED)mShared->state=TrackShared::ACTIVE;
        else if(mShared->state!=TrackShared::ACTIVE)mShared->state=TrackShared::FILLING;
    }
    mNewPosition=mPosition+mUpdatePeriod;
    mCallbackPaused=false;wakeCallbacks();
    androdos::audio::wakeMixer();
    return NO_ERROR;
}

void AudioTrack::stop() {
    std::lock_guard<std::mutex> l(mLock);
    if(!mShared || (mState!=STATE_ACTIVE && mState!=STATE_PAUSED))return;
    mState=STATE_STOPPED;
    {
        std::lock_guard<std::mutex> g(mShared->lock);
        if(mSharedBuffer!=0){
            // clear buffer position and loop count.
            mShared->state=TrackShared::STOPPED;mShared->staticPosition=0;
            mShared->loopStart=mShared->loopEnd=0;mShared->loopCount=0;mShared->fifo.clear();mShared->phase=0;
        }else if(mShared->state==TrackShared::PAUSED){
            // Not on the active list (a paused track leaves it): AudioFlinger
            // resets the track; nothing more is played.
            mShared->state=TrackShared::STOPPED;mShared->consumed=mShared->written;mShared->fifo.clear();mShared->phase=0;
        }else{
            // Still on the active list, playing or still filling to its start
            // threshold: a stopped mixer track is ready (Track::isReady()) and
            // prepareTracks_l() mixes what was written until none is left.
            mShared->state=TrackShared::STOPPING;
        }
        ++mShared->interrupts;
    }
    mShared->space.notify_all();
    mCallbackPaused=true;
    androdos::audio::wakeMixer();
}

bool AudioTrack::stopped() const {
    std::lock_guard<std::mutex> l(mLock);
    return mState!=STATE_ACTIVE;
}

void AudioTrack::flush() {
    std::lock_guard<std::mutex> l(mLock);
    if(!mShared || mSharedBuffer!=0 || mState==STATE_ACTIVE)return;
    // clear playback marker and periodic update counter
    mMarkerPosition=0;mMarkerReached=false;mUpdatePeriod=0;
    mState=STATE_FLUSHED;
    {
        std::lock_guard<std::mutex> g(mShared->lock);
        mShared->consumed=mShared->written;mShared->fifo.clear();mShared->phase=0;
        mShared->state=TrackShared::STOPPED;++mShared->interrupts;
    }
    mShared->space.notify_all();
}

void AudioTrack::pause() {
    std::lock_guard<std::mutex> l(mLock);
    if(mState==STATE_ACTIVE)mState=STATE_PAUSED;
    else if(mState==STATE_STOPPING)mState=STATE_PAUSED_STOPPING;
    else return;
    {
        std::lock_guard<std::mutex> g(mShared->lock);
        if(mShared->state!=TrackShared::STOPPED)mShared->state=TrackShared::PAUSED;
        ++mShared->interrupts;
    }
    mShared->space.notify_all();
    mCallbackPaused=true;
}

status_t AudioTrack::setVolume(float left,float right) {
    // This duplicates a test by AudioTrack JNI, but that is not the only caller
    if(std::isnan(left) || left<0.0f || left>1.0f || std::isnan(right) || right<0.0f || right>1.0f)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);
    mVolume[0]=left;mVolume[1]=right;
    if(mShared){std::lock_guard<std::mutex> g(mShared->lock);mShared->volume[0]=left;mShared->volume[1]=right;}
    return NO_ERROR;
}

status_t AudioTrack::setAuxEffectSendLevel(float level) {
    if(std::isnan(level) || level<0.0f || level>1.0f)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);
    mSendLevel=level;return NO_ERROR;
}
void AudioTrack::getAuxEffectSendLevel(float* level) const {
    if(level){std::lock_guard<std::mutex> l(mLock);*level=mSendLevel;}
}
status_t AudioTrack::attachAuxEffect(int effectId) {
    std::lock_guard<std::mutex> l(mLock);
    if(effectId!=0)return BAD_VALUE;  // no audio effects in the host server yet
    mAuxEffectId=0;return NO_ERROR;
}

status_t AudioTrack::setSampleRate(uint32_t rate) {
    std::lock_guard<std::mutex> l(mLock);
    if(rate==mSampleRate)return NO_ERROR;
    if(mFlags&AUDIO_OUTPUT_FLAG_FAST)return INVALID_OPERATION;
    // NOTE: it is theoretically possible, but highly unlikely, that a device change
    // could mean a previously allowed sampling rate is no longer allowed.
    if(rate==0 || rate>androdos::audio::kOutputRate*AUDIO_RESAMPLER_DOWN_RATIO_MAX)return BAD_VALUE;
    mSampleRate=rate;
    std::lock_guard<std::mutex> g(mShared->lock);mShared->sampleRate=rate;
    return NO_ERROR;
}
uint32_t AudioTrack::getSampleRate() const {
    std::lock_guard<std::mutex> l(mLock);return mSampleRate;
}
status_t AudioTrack::setPlaybackRate(const AudioPlaybackRate& playbackRate) {
    std::lock_guard<std::mutex> l(mLock);
    if(isAudioPlaybackRateEqual(playbackRate,mPlaybackRate))return NO_ERROR;
    if(!isAudioPlaybackRateValid(playbackRate))return BAD_VALUE;
    // Time stretching (Sonic in AudioFlinger) is not in the host mixer yet.
    if(std::fabs(playbackRate.mSpeed-1.0f)>AUDIO_TIMESTRETCH_SPEED_MIN_DELTA ||
       std::fabs(playbackRate.mPitch-1.0f)>AUDIO_TIMESTRETCH_PITCH_MIN_DELTA)return INVALID_OPERATION;
    mPlaybackRate=playbackRate;return NO_ERROR;
}
const AudioPlaybackRate& AudioTrack::getPlaybackRate() {
    std::lock_guard<std::mutex> l(mLock);return mPlaybackRate;
}
status_t AudioTrack::setDualMonoMode(audio_dual_mono_mode_t mode) {
    std::lock_guard<std::mutex> l(mLock);mDualMonoMode=mode;return NO_ERROR;
}
status_t AudioTrack::getDualMonoMode(audio_dual_mono_mode_t* mode) const {
    if(!mode)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);*mode=mDualMonoMode;return NO_ERROR;
}
status_t AudioTrack::setAudioDescriptionMixLevel(float leveldB) {
    if(!std::isfinite(leveldB) && leveldB!=-__builtin_huge_valf())return BAD_VALUE;
    if(leveldB>48.0f)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);mAudioDescriptionMixLeveldB=leveldB;return NO_ERROR;
}
status_t AudioTrack::getAudioDescriptionMixLevel(float* leveldB) const {
    if(!leveldB)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);*leveldB=mAudioDescriptionMixLeveldB;return NO_ERROR;
}

ssize_t AudioTrack::getBufferSizeInFrames() {
    std::lock_guard<std::mutex> l(mLock);
    if(mStatus!=NO_ERROR)return NO_INIT;
    return static_cast<ssize_t>(mBufferSizeInFrames);
}
ssize_t AudioTrack::setBufferSizeInFrames(size_t bufferSizeInFrames) {
    std::lock_guard<std::mutex> l(mLock);
    if(mStatus!=NO_ERROR)return NO_INIT;
    if(mSharedBuffer!=0)return INVALID_OPERATION;
    // Coerced into the valid range: at least two mixer periods, at most the capacity.
    const size_t minimum=std::min(mFrameCount,2*androdos::audio::kOutputPeriodFrames*mSampleRate/androdos::audio::kOutputRate+2);
    mBufferSizeInFrames=std::clamp(bufferSizeInFrames,minimum,mFrameCount);
    std::lock_guard<std::mutex> g(mShared->lock);mShared->bufferSize=mBufferSizeInFrames;
    return static_cast<ssize_t>(mBufferSizeInFrames);
}
ssize_t AudioTrack::getStartThresholdInFrames() const {
    std::lock_guard<std::mutex> l(mLock);
    if(mStatus!=NO_ERROR)return NO_INIT;
    return static_cast<ssize_t>(mStartThresholdInFrames);
}
ssize_t AudioTrack::setStartThresholdInFrames(size_t startThresholdInFrames) {
    std::lock_guard<std::mutex> l(mLock);
    if(mStatus!=NO_ERROR)return NO_INIT;
    if(mSharedBuffer!=0)return INVALID_OPERATION;
    mStartThresholdInFrames=std::clamp<size_t>(startThresholdInFrames,1,mFrameCount);
    std::lock_guard<std::mutex> g(mShared->lock);mShared->startThreshold=mStartThresholdInFrames;
    return static_cast<ssize_t>(mStartThresholdInFrames);
}

uint32_t AudioTrack::latency() {
    std::lock_guard<std::mutex> l(mLock);
    // The output latency plus the track's buffer at its rate (updateLatency_l()).
    return androdos::audio::kOutputLatencyMs+static_cast<uint32_t>((1000ULL*mFrameCount)/(mSampleRate?mSampleRate:1));
}
audio_stream_type_t AudioTrack::streamType() const {return mStreamType;}

status_t AudioTrack::setLoop(uint32_t loopStart,uint32_t loopEnd,int loopCount) {
    if(mSharedBuffer==0)return INVALID_OPERATION;
    constexpr uint32_t MIN_LOOP=16;  // AudioTrack.h: loops shorter than this are refused
    if(loopCount==0){
        ;
    }else if(loopCount>=-1 && loopStart<loopEnd && loopEnd<=mFrameCount && loopEnd-loopStart>=MIN_LOOP){
        ;
    }else return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);
    // See setPosition() regarding setting parameters such as loop points or position while active
    if(mState==STATE_ACTIVE)return INVALID_OPERATION;
    mLoopCount=loopCount;mLoopEnd=loopEnd;mLoopStart=loopStart;mLoopCountNotified=loopCount;
    std::lock_guard<std::mutex> g(mShared->lock);
    mShared->loopStart=loopStart;mShared->loopEnd=loopEnd;mShared->loopCount=loopCount;mShared->bufferEnd=false;
    return NO_ERROR;
}

status_t AudioTrack::setMarkerPosition(uint32_t marker) {
    std::lock_guard<std::mutex> l(mLock);
    // The only purpose of setting marker position is to get a callback
    if(!mCallback.promote())return INVALID_OPERATION;
    mMarkerPosition=marker;mMarkerReached=false;
    wakeCallbacks();
    return NO_ERROR;
}
status_t AudioTrack::getMarkerPosition(uint32_t* marker) const {
    if(marker==nullptr)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);*marker=mMarkerPosition;return NO_ERROR;
}
status_t AudioTrack::setPositionUpdatePeriod(uint32_t updatePeriod) {
    std::lock_guard<std::mutex> l(mLock);
    // The only purpose of setting position update period is to get a callback
    if(!mCallback.promote())return INVALID_OPERATION;
    mNewPosition=updateAndGetPosition_l()+updatePeriod;
    mUpdatePeriod=updatePeriod;
    wakeCallbacks();
    return NO_ERROR;
}
status_t AudioTrack::getPositionUpdatePeriod(uint32_t* updatePeriod) const {
    if(updatePeriod==nullptr)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);*updatePeriod=mUpdatePeriod;return NO_ERROR;
}
status_t AudioTrack::setPosition(uint32_t position) {
    if(mSharedBuffer==0)return INVALID_OPERATION;
    if(position>mFrameCount)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);
    if(mState==STATE_ACTIVE)return INVALID_OPERATION;
    // After setting the position, use full update period before notification.
    mNewPosition=updateAndGetPosition_l()+mUpdatePeriod;
    std::lock_guard<std::mutex> g(mShared->lock);
    mShared->staticPosition=position;mShared->bufferEnd=false;mShared->fifo.clear();mShared->phase=0;
    return NO_ERROR;
}
status_t AudioTrack::getPosition(uint32_t* position) {
    if(position==nullptr)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);
    if(!mShared)return NO_INIT;
    // IAudioTrack::stop() isn't synchronous; we don't know when presentation completes
    if(mState==STATE_STOPPED || mState==STATE_FLUSHED){*position=0;return NO_ERROR;}
    *position=updateAndGetPosition_l();
    return NO_ERROR;
}
status_t AudioTrack::getBufferPosition(uint32_t* position) {
    if(mSharedBuffer==0)return INVALID_OPERATION;
    if(position==nullptr)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);
    std::lock_guard<std::mutex> g(mShared->lock);
    *position=static_cast<uint32_t>(mShared->staticPosition);return NO_ERROR;
}
status_t AudioTrack::reload() {
    if(mSharedBuffer==0)return INVALID_OPERATION;
    std::lock_guard<std::mutex> l(mLock);
    if(mState==STATE_ACTIVE)return INVALID_OPERATION;
    mNewPosition=mUpdatePeriod;
    (void)updateAndGetPosition_l();
    mPositionBase+=mPosition;mPosition=0;
    std::lock_guard<std::mutex> g(mShared->lock);
    mShared->staticPosition=0;mShared->bufferEnd=false;mShared->fifo.clear();mShared->phase=0;
    return NO_ERROR;
}

status_t AudioTrack::setOutputDevice(audio_port_handle_t deviceId) {
    std::lock_guard<std::mutex> l(mLock);
    // One output, the Windows default render device, and no audio ports are
    // listed to AudioManager yet: only "no preference" can be selected.
    if(deviceId!=AUDIO_PORT_HANDLE_NONE)return BAD_VALUE;
    mSelectedDeviceId=deviceId;return NO_ERROR;
}
audio_port_handle_t AudioTrack::getOutputDevice() {
    std::lock_guard<std::mutex> l(mLock);return mSelectedDeviceId;
}
DeviceIdVector AudioTrack::getRoutedDeviceIds() {
    // AudioManager lists no audio ports yet (AudioSystem.listAudioPorts is not
    // served), so no routed device can be named: the app sees none.
    return {};
}
status_t AudioTrack::addAudioDeviceCallback(const sp<AudioSystem::AudioDeviceCallback>& callback) {
    if(callback==nullptr)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);
    if(mDeviceCallback==callback)return INVALID_OPERATION;
    mDeviceCallback=callback;return NO_ERROR;  // the routing never changes: no update is sent
}
status_t AudioTrack::removeAudioDeviceCallback(const sp<AudioSystem::AudioDeviceCallback>& callback) {
    if(callback==nullptr)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);
    if(mDeviceCallback!=callback)return INVALID_OPERATION;
    mDeviceCallback.clear();return NO_ERROR;
}
void AudioTrack::setAudioTrackCallback(const sp<media::IAudioTrackCallback>& callback) {
    std::lock_guard<std::mutex> l(mLock);mAudioTrackCallback=callback;  // codec format changes: offload only
}

ssize_t AudioTrack::write(const void* buffer,size_t userSize,bool blocking) {
    if(mTransfer!=TRANSFER_SYNC && mTransfer!=TRANSFER_SYNC_NOTIF_CALLBACK)return INVALID_OPERATION;
    if(ssize_t(userSize)<0 || (buffer==nullptr && userSize!=0))return BAD_VALUE;
    std::shared_ptr<TrackShared> shared;
    {std::lock_guard<std::mutex> l(mLock);shared=mShared;}
    if(!shared)return NO_INIT;
    // Less than a frame: nothing to write, 0 (AudioTrack::write's loop does
    // not run; WOULD_BLOCK is only for a full buffer). NuPlayer's renderer
    // writes its end of stream as an empty buffer and waits for this 0.
    if(userSize<mFrameSize)return 0;
    const auto* in=static_cast<const uint8_t*>(buffer);
    size_t written=0;
    std::unique_lock<std::mutex> g(shared->lock);
    const uint64_t interrupts=shared->interrupts;
    while(userSize-written>=mFrameSize){
        const uint64_t filled=shared->written-shared->consumed;
        const size_t room=filled>=shared->bufferSize ? 0 : static_cast<size_t>(shared->bufferSize-filled);
        if(room==0){
            if(!blocking || shared->released || shared->interrupts!=interrupts)break;
            shared->space.wait_for(g,std::chrono::milliseconds(50));
            continue;
        }
        size_t frames=std::min(room,(userSize-written)/mFrameSize);
        while(frames){
            const size_t at=static_cast<size_t>(shared->written%shared->frameCount);
            const size_t take=std::min(frames,shared->frameCount-at);
            std::memcpy(shared->data+at*mFrameSize,in+written,take*mFrameSize);
            shared->written+=take;written+=take*mFrameSize;frames-=take;
        }
        androdos::audio::wakeMixer();
    }
    g.unlock();
    if(written==0)return blocking ? (shared->released ? NO_INIT : WOULD_BLOCK) : WOULD_BLOCK;
    std::lock_guard<std::mutex> l(mLock);
    mFramesWritten+=written/mFrameSize;
    return static_cast<ssize_t>(written);
}

status_t AudioTrack::getTimestamp(AudioTimestamp& timestamp) {
    std::lock_guard<std::mutex> l(mLock);
    if(!mShared)return NO_INIT;
    // As getTimestamp_l(): stopped or flushed, the position is known to be 0
    // (WOULD_BLOCK, "zero" for NuPlayer); a stopping mixer track has none.
    if(mState==STATE_STOPPING || mState==STATE_PAUSED_STOPPING)return INVALID_OPERATION;
    if(mState!=STATE_ACTIVE && mState!=STATE_PAUSED)return WOULD_BLOCK;
    uint64_t position;int64_t nanos;
    {std::lock_guard<std::mutex> g(mShared->lock);position=mShared->timestampPosition;nanos=mShared->timestampNanos;}
    if(nanos==0 || nanos<mTimestampAfterNs || position<mPositionBase)return WOULD_BLOCK;
    timestamp.mPosition=static_cast<uint32_t>(position-mPositionBase);
    timestamp.mTime.tv_sec=static_cast<time_t>(nanos/1000000000);
    timestamp.mTime.tv_nsec=static_cast<long>(nanos%1000000000);
    return NO_ERROR;
}

uint32_t AudioTrack::getUnderrunCount() const {
    std::lock_guard<std::mutex> l(mLock);
    if(!mShared)return 0;
    std::lock_guard<std::mutex> g(mShared->lock);return mShared->underruns;
}

status_t AudioTrack::getMetrics(mediametrics::Item*& item) {
    std::lock_guard<std::mutex> l(mLock);
    if(!mShared)return NO_INIT;
    // AudioTrack::MediaMetrics::gather()'s properties (MediaMetricsConstants.h names).
    item=new mediametrics::Item("audiotrack");
    item->setCString("android.media.audiotrack.streamtype",std::to_string(mStreamType).c_str())
        .setInt32("android.media.audiotrack.sampleRate",static_cast<int32_t>(mSampleRate))
        .setInt64("android.media.audiotrack.channelMask",static_cast<int64_t>(mChannelMask))
        .setInt32("android.media.audiotrack.underrunFrames",0)
        .setCString("android.media.audiotrack.encoding",std::to_string(mFormat).c_str())
        .setInt32("android.media.audiotrack.portId",static_cast<int32_t>(mPortId));
    return NO_ERROR;
}

status_t AudioTrack::setParameters(const String8&) {
    return INVALID_OPERATION;  // offload codec parameters: no offloaded tracks
}
status_t AudioTrack::selectPresentation(int,int) {
    return INVALID_OPERATION;  // multi-presentation streams are offload-only
}
media::VolumeShaper::Status AudioTrack::applyVolumeShaper(const sp<media::VolumeShaper::Configuration>&,
                                                          const sp<media::VolumeShaper::Operation>&) {
    return INVALID_OPERATION;  // the host mixer has no volume shapers yet
}
sp<media::VolumeShaper::State> AudioTrack::getVolumeShaperState(int) {return nullptr;}
void AudioTrack::setLogSessionId(const char* logSessionId) {
    std::lock_guard<std::mutex> l(mLock);mLogSessionId=logSessionId?logSessionId:"";
}
void AudioTrack::setPlayerIId(int playerIId) {
    std::lock_guard<std::mutex> l(mLock);mPlayerIId=playerIId;
}

}  // namespace android
