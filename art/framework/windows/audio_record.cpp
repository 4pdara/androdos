// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Parts follow frameworks/av media/libaudioclient/AudioRecord.cpp (Copyright
// 2008 The Android Open Source Project, Apache License 2.0): the minimum frame
// count, start() resetting the position and the marker, read() not blocking
// once stopped, and the marker and periodic-position rules of
// processAudioBuffer().
//
// AndroDos (Windows): the host AudioRecord behind the original
// android_media_AudioRecord.cpp JNI (media/AudioRecord.h in this directory's
// media/ stand-ins), the MediaRecorder service and OpenSL ES. Its buffer is
// filled from the engine's microphone (microphone_client.cpp) as AudioFlinger's
// RecordThread fills the shared one: what finds no room is dropped (an
// overrun) and does not move the position. The sound stays in this buffer.
// See art/framework/MEDIA-HOST.md, "The microphone".
#include <windows.h>
#include <jni.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <media/AudioRecord.h>
#include "audio_host.h"
#include "microphone_client.h"

JavaVM* AndroDosAudioJavaVm();
// audio_runtime.cpp: HostMicrophone's answers and what it is told.
bool AndroDosMicrophoneAllowed();
void AndroDosRecordingChanged(int port, int session, int source, int rate, int channels, int format, bool active);

namespace mic=androdos::microphone;

namespace android {

namespace {
// What the engine records and this file turns into the app's format.
bool supportedFormat(audio_format_t format){return androdos::audio::bytesPerSample(format)!=0;}
uint32_t captured(audio_format_t format) {
    return format==AUDIO_FORMAT_PCM_16_BIT || format==AUDIO_FORMAT_PCM_8_BIT ? mic::kPcm16 : mic::kFloat;
}
void convert(audio_format_t format,uint8_t* to,const uint8_t* from,size_t samples) {
    if(format==AUDIO_FORMAT_PCM_16_BIT){std::memcpy(to,from,samples*2);return;}
    if(format==AUDIO_FORMAT_PCM_FLOAT){std::memcpy(to,from,samples*4);return;}
    if(format==AUDIO_FORMAT_PCM_8_BIT){
        for(size_t i=0;i<samples;++i){int16_t value;std::memcpy(&value,from+i*2,2);to[i]=static_cast<uint8_t>((value>>8)+128);}
        return;
    }
    for(size_t i=0;i<samples;++i){
        float value;std::memcpy(&value,from+i*4,4);
        if(format==AUDIO_FORMAT_PCM_24_BIT_PACKED){
            const int32_t s=static_cast<int32_t>(std::lrint(std::clamp(value*8388608.0,-8388608.0,8388607.0)));
            to[i*3]=static_cast<uint8_t>(s);to[i*3+1]=static_cast<uint8_t>(s>>8);to[i*3+2]=static_cast<uint8_t>(s>>16);
        }else{  // AUDIO_FORMAT_PCM_32_BIT, and 8.24 in 32 bits
            const double scale=format==AUDIO_FORMAT_PCM_8_24_BIT ? 8388608.0 : 2147483648.0;
            const int32_t s=static_cast<int32_t>(std::llrint(std::clamp(value*scale,-2147483648.0,2147483647.0)));
            std::memcpy(to+i*4,&s,4);
        }
    }
}
}  // namespace

struct AudioRecord::Buffer final : mic::Sink {
    audio_format_t format=AUDIO_FORMAT_PCM_16_BIT;
    size_t channels=1,frameSize=2,frameCount=0;
    std::vector<uint8_t> ring;
    std::mutex lock;
    std::condition_variable filled;
    // Under lock; counted from the last start().
    uint64_t written=0,read=0,lost=0;
    uint64_t interrupts=0;
    uint32_t overruns=0;
    bool overrun=false;
    int64_t recorded=0,nanos=0;  // frames the device had recorded at a CLOCK_MONOTONIC time

    void sound(const void* data,size_t frames,uint64_t missed,int64_t when) override {
        {
            std::lock_guard<std::mutex> g(lock);
            lost+=missed;recorded+=static_cast<int64_t>(missed+frames);nanos=when;
            const size_t room=static_cast<size_t>(frameCount-(written-read)),take=std::min(room,frames);
            const size_t source=(format==AUDIO_FORMAT_PCM_16_BIT || format==AUDIO_FORMAT_PCM_8_BIT ? 2 : 4)*channels;
            const auto* from=static_cast<const uint8_t*>(data);
            for(size_t done=0;done<take;){
                const size_t at=static_cast<size_t>((written+done)%frameCount),part=std::min(take-done,frameCount-at);
                convert(format,ring.data()+at*frameSize,from+done*source,part*channels);
                done+=part;
            }
            written+=take;
            if(take<frames || missed){lost+=frames-take;if(!overrun){overrun=true;++overruns;}}
            else overrun=false;
        }
        filled.notify_all();
    }
};

// 20 ms, in whole 16 frames, as a device's input delivers them.
status_t AudioSystem::getInputBufferSize(uint32_t sampleRate,audio_format_t format,audio_channel_mask_t channelMask,size_t* buffSize) {
    if(!buffSize)return BAD_VALUE;
    *buffSize=0;
    const uint32_t channels=audio_is_input_channel(channelMask) ? audio_channel_count_from_in_mask(channelMask) : 0;
    if(sampleRate<mic::kLowestRate || sampleRate>mic::kHighestRate || !supportedFormat(format) || channels==0 || channels>mic::kMostChannels ||
       !mic::present())return BAD_VALUE;
    *buffSize=((sampleRate/50+15)&~size_t{15})*audio_bytes_per_frame(channels,format);
    return NO_ERROR;
}

status_t AudioRecord::getMinFrameCount(size_t* frameCount,uint32_t sampleRate,audio_format_t format,audio_channel_mask_t channelMask) {
    if(!frameCount)return BAD_VALUE;
    size_t size=0;
    const status_t status=AudioSystem::getInputBufferSize(sampleRate,format,channelMask,&size);
    if(status!=NO_ERROR)return status;
    // We double the size of input buffer for ping pong use of record buffer.
    *frameCount=size*2/audio_bytes_per_frame(audio_channel_count_from_in_mask(channelMask),format);
    return *frameCount==0 ? BAD_VALUE : NO_ERROR;
}

AudioRecord::AudioRecord(const AttributionSourceState& client) : mAttributionSource(client) {}

AudioRecord::~AudioRecord() {
    stop();
    stopCallbacks();
}

status_t AudioRecord::set(audio_source_t inputSource,uint32_t sampleRate,audio_format_t format,audio_channel_mask_t channelMask,
                          size_t frameCount,const wp<IAudioRecordCallback>& callback,uint32_t,bool threadCanCallJava,
                          audio_session_t sessionId,transfer_type transferType,audio_input_flags_t flags,uint32_t,pid_t,
                          const audio_attributes_t* pAttributes,audio_port_handle_t selectedDeviceId,
                          audio_microphone_direction_t,float,int32_t maxSharedAudioHistoryMs) {
    std::lock_guard<std::mutex> l(mLock);
    if(mBuffer)return INVALID_OPERATION;  // set() only once
    if(pAttributes)mAttributes=*pAttributes;
    else mAttributes.source=inputSource;
    if(sampleRate==0)sampleRate=androdos::audio::kOutputRate;
    if(format==AUDIO_FORMAT_DEFAULT)format=AUDIO_FORMAT_PCM_16_BIT;
    // Compressed recording, the system's shared history and what other apps
    // play (REMOTE_SUBMIX and the like) are for system apps and hardware.
    if(transferType==TRANSFER_CALLBACK || transferType==TRANSFER_OBTAIN || (flags&AUDIO_INPUT_FLAG_DIRECT) || maxSharedAudioHistoryMs!=0)return mStatus=BAD_VALUE;
    switch(mAttributes.source){
    case AUDIO_SOURCE_DEFAULT:case AUDIO_SOURCE_MIC:case AUDIO_SOURCE_CAMCORDER:case AUDIO_SOURCE_VOICE_RECOGNITION:
    case AUDIO_SOURCE_VOICE_COMMUNICATION:case AUDIO_SOURCE_UNPROCESSED:case AUDIO_SOURCE_VOICE_PERFORMANCE:break;
    default:return mStatus=PERMISSION_DENIED;
    }
    mTransfer=TRANSFER_SYNC;
    mFormat=format;mChannelMask=channelMask;mSampleRate=sampleRate;
    size_t minimum=0;
    if(const status_t status=getMinFrameCount(&minimum,sampleRate,format,channelMask);status!=NO_ERROR){
        static std::atomic<bool> logged{false};
        if(!logged.exchange(true)){std::fprintf(stderr,"ANDRODOS_AUDIO_RECORD setup=init-failed microphone=%d\n",mic::present()?1:0);std::fflush(stderr);}
        return mStatus=status;
    }
    // AudioFlinger: the permission of the app, without which there is no recorder.
    if(!AndroDosMicrophoneAllowed()){
        static std::atomic<bool> logged{false};
        if(!logged.exchange(true)){std::fprintf(stderr,"ANDRODOS_AUDIO_RECORD setup=permission-denied\n");std::fflush(stderr);}
        return mStatus=PERMISSION_DENIED;
    }
    mChannelCount=audio_channel_count_from_in_mask(channelMask);
    mFrameSize=audio_bytes_per_frame(mChannelCount,format);
    mFrameCount=std::max(frameCount,minimum);
    // A minute of the highest rate; more than that no buffer needs.
    if(mFrameCount>size_t{60}*mic::kHighestRate)return mStatus=BAD_VALUE;
    mSelectedDeviceId=selectedDeviceId;
    mSessionId=sessionId==AUDIO_SESSION_ALLOCATE ? static_cast<audio_session_t>(AudioSystem::newAudioUniqueId(AUDIO_UNIQUE_ID_USE_SESSION)) : sessionId;
    mPortId=static_cast<audio_port_handle_t>(AudioSystem::newAudioUniqueId(AUDIO_UNIQUE_ID_USE_INPUT));
    auto buffer=std::make_shared<Buffer>();
    buffer->format=format;buffer->channels=mChannelCount;buffer->frameSize=mFrameSize;buffer->frameCount=mFrameCount;
    buffer->ring.resize(mFrameCount*mFrameSize);
    mBuffer=std::move(buffer);
    mCallback=callback;
    if(callback!=nullptr){
        // libaudioclient's AudioRecordThread; it may call Java.
        mCallbackThread=std::thread([this,threadCanCallJava]{
            JavaVM* vm=threadCanCallJava?AndroDosAudioJavaVm():nullptr;JNIEnv* env=nullptr;
            JavaVMAttachArgs args{JNI_VERSION_1_6,const_cast<char*>("AudioRecord"),nullptr};
            const bool attached=vm && vm->AttachCurrentThreadAsDaemon(&env,&args)==JNI_OK;
            callbackLoop();
            if(attached)vm->DetachCurrentThread();
        });
    }
    return mStatus=NO_ERROR;
}

void AudioRecord::stopCallbacks() {
    {
        std::lock_guard<std::mutex> l(mLock);
        mCallbackExit=true;
    }
    mCallbackWake.notify_all();
    if(mCallbackThread.joinable() && mCallbackThread.get_id()!=std::this_thread::get_id())mCallbackThread.join();
    else if(mCallbackThread.joinable())mCallbackThread.detach();
}
void AudioRecord::wakeCallbacks(){++mCallbackKick;mCallbackWake.notify_all();}

// processAudioBuffer()'s overrun, marker and new-position notifications.
void AudioRecord::callbackLoop() {
    uint32_t overruns=0;
    std::unique_lock<std::mutex> l(mLock);
    while(!mCallbackExit){
        const uint64_t kick=mCallbackKick;
        const auto woken=[&]{return mCallbackExit || mCallbackKick!=kick;};
        if(mActive)mCallbackWake.wait_for(l,std::chrono::milliseconds(10),woken);
        else mCallbackWake.wait(l,woken);
        if(mCallbackExit)break;
        if(!mActive)continue;
        sp<IAudioRecordCallback> callback=mCallback.promote();
        if(!callback){mCallback=nullptr;break;}
        uint32_t position,seen;
        {std::lock_guard<std::mutex> g(mBuffer->lock);position=static_cast<uint32_t>(mBuffer->written);seen=mBuffer->overruns;}
        bool markerReached=false;const uint32_t markerPosition=mMarkerPosition;
        // uses 32 bit wraparound for comparison with position.
        if(!mMarkerReached && markerPosition>0 && int32_t(position-markerPosition)>=0){mMarkerReached=markerReached=true;}
        size_t newPosCount=0;uint32_t newPosition=mNewPosition;const uint32_t updatePeriod=mUpdatePeriod;
        if(updatePeriod>0 && int32_t(position-newPosition)>=0){
            newPosCount=((position-newPosition)/updatePeriod)+1;
            mNewPosition+=static_cast<uint32_t>(updatePeriod*newPosCount);
        }
        l.unlock();
        if(seen!=overruns){overruns=seen;callback->onOverrun();}
        if(markerReached)callback->onMarker(markerPosition);
        while(newPosCount>0){callback->onNewPos(newPosition);newPosition+=updatePeriod;--newPosCount;}
        callback.clear();  // the last reference may go here: this thread can call Java
        l.lock();
    }
}

status_t AudioRecord::start(AudioSystem::sync_event_t,audio_session_t) {
    std::lock_guard<std::mutex> l(mLock);
    if(mStatus!=NO_ERROR)return NO_INIT;
    if(mActive)return NO_ERROR;
    {
        // The data and the position as seen by the client start at 0.
        std::lock_guard<std::mutex> g(mBuffer->lock);
        mBuffer->written=mBuffer->read=mBuffer->lost=0;mBuffer->recorded=mBuffer->nanos=0;mBuffer->overruns=0;mBuffer->overrun=false;
    }
    mNewPosition=mUpdatePeriod;
    mMarkerReached=false;  // the marker counts again: the position is 0
    // Two inputs: Windows' default device, or the one it uses for calls.
    const mic::Format format{mSampleRate,mChannelCount,captured(mFormat),
                             mAttributes.source==AUDIO_SOURCE_VOICE_COMMUNICATION ? uint32_t(mic::kCall) : uint32_t(mic::kGeneral)};
    const uint32_t status=mic::start(format,mBuffer.get());
    if(status!=mic::kOk){
        std::fprintf(stderr,"ANDRODOS_AUDIO_RECORD start=failed status=%u\n",status);std::fflush(stderr);
        return status==mic::kNotAllowed || status==mic::kBlocked ? PERMISSION_DENIED : INVALID_OPERATION;
    }
    mActive=mRouted=true;
    AndroDosRecordingChanged(mPortId,mSessionId,mAttributes.source,static_cast<int>(mSampleRate),static_cast<int>(mChannelCount),static_cast<int>(mFormat),true);
    if(mDeviceCallback!=nullptr)mDeviceCallback->onAudioDeviceUpdate(AUDIO_IO_HANDLE_NONE,{mic::kDeviceId});
    wakeCallbacks();
    return NO_ERROR;
}

void AudioRecord::stop_l() {
    if(!mActive)return;
    mActive=false;
    mic::stop(mBuffer.get());
    uint64_t frames,lost;uint32_t overruns;
    {
        std::lock_guard<std::mutex> g(mBuffer->lock);
        ++mBuffer->interrupts;frames=mBuffer->written;lost=mBuffer->lost;overruns=mBuffer->overruns;
    }
    mBuffer->filled.notify_all();
    std::fprintf(stderr,"ANDRODOS_AUDIO_RECORD stop frames=%llu lost=%llu overruns=%u\n",static_cast<unsigned long long>(frames),
                 static_cast<unsigned long long>(lost),overruns);std::fflush(stderr);
    AndroDosRecordingChanged(mPortId,mSessionId,mAttributes.source,static_cast<int>(mSampleRate),static_cast<int>(mChannelCount),static_cast<int>(mFormat),false);
}
void AudioRecord::stop() {
    std::lock_guard<std::mutex> l(mLock);
    stop_l();
}
bool AudioRecord::stopped() const {
    std::lock_guard<std::mutex> l(mLock);return !mActive;
}

ssize_t AudioRecord::read(void* buffer,size_t userSize,bool blocking) {
    if(ssize_t(userSize)<0 || (buffer==nullptr && userSize!=0))return BAD_VALUE;
    std::shared_ptr<Buffer> shared;
    {
        std::lock_guard<std::mutex> l(mLock);
        if(!mBuffer)return NO_INIT;
        shared=mBuffer;
        if(!mActive)blocking=false;  // Non-blocking if track is stopped
    }
    auto* out=static_cast<uint8_t*>(buffer);
    size_t done=0;
    std::unique_lock<std::mutex> g(shared->lock);
    const uint64_t interrupts=shared->interrupts;
    while(userSize-done>=mFrameSize){
        const size_t ready=static_cast<size_t>(shared->written-shared->read);
        if(ready==0){
            if(!blocking || shared->interrupts!=interrupts)break;
            shared->filled.wait(g);
            continue;
        }
        const size_t at=static_cast<size_t>(shared->read%shared->frameCount);
        const size_t frames=std::min({ready,(userSize-done)/mFrameSize,shared->frameCount-at});
        std::memcpy(out+done,shared->ring.data()+at*mFrameSize,frames*mFrameSize);
        shared->read+=frames;done+=frames*mFrameSize;
    }
    return done==0 && userSize>=mFrameSize ? WOULD_BLOCK : static_cast<ssize_t>(done);
}

status_t AudioRecord::setMarkerPosition(uint32_t marker) {
    std::lock_guard<std::mutex> l(mLock);
    // The only purpose of setting marker position is to get a callback
    if(!mCallback.promote())return INVALID_OPERATION;
    mMarkerPosition=marker;mMarkerReached=false;
    wakeCallbacks();
    return NO_ERROR;
}
status_t AudioRecord::getMarkerPosition(uint32_t* marker) const {
    if(!marker)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);*marker=mMarkerPosition;return NO_ERROR;
}
status_t AudioRecord::setPositionUpdatePeriod(uint32_t updatePeriod) {
    std::lock_guard<std::mutex> l(mLock);
    // The only purpose of setting position update period is to get a callback
    if(!mCallback.promote())return INVALID_OPERATION;
    {std::lock_guard<std::mutex> g(mBuffer->lock);mNewPosition=static_cast<uint32_t>(mBuffer->written)+updatePeriod;}
    mUpdatePeriod=updatePeriod;
    wakeCallbacks();
    return NO_ERROR;
}
status_t AudioRecord::getPositionUpdatePeriod(uint32_t* updatePeriod) const {
    if(!updatePeriod)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);*updatePeriod=mUpdatePeriod;return NO_ERROR;
}
status_t AudioRecord::getPosition(uint32_t* position) const {
    if(!position)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);
    if(!mBuffer)return NO_INIT;
    std::lock_guard<std::mutex> g(mBuffer->lock);*position=static_cast<uint32_t>(mBuffer->written);return NO_ERROR;
}
uint32_t AudioRecord::getInputFramesLost() const {
    std::lock_guard<std::mutex> l(mLock);
    if(!mBuffer)return 0;
    std::lock_guard<std::mutex> g(mBuffer->lock);return static_cast<uint32_t>(mBuffer->lost);
}
status_t AudioRecord::getTimestamp(ExtendedTimestamp* timestamp) {
    if(!timestamp)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);
    if(!mBuffer)return NO_INIT;
    std::lock_guard<std::mutex> g(mBuffer->lock);
    if(mBuffer->nanos==0)return WOULD_BLOCK;  // nothing recorded since start()
    timestamp->clear();
    timestamp->mPosition[ExtendedTimestamp::LOCATION_CLIENT]=static_cast<int64_t>(mBuffer->read);
    timestamp->mTimeNs[ExtendedTimestamp::LOCATION_CLIENT]=0;
    for(const auto place:{ExtendedTimestamp::LOCATION_SERVER,ExtendedTimestamp::LOCATION_KERNEL}){
        timestamp->mPosition[place]=mBuffer->recorded;timestamp->mTimeNs[place]=mBuffer->nanos;
    }
    // CLOCK_BOOTTIME and CLOCK_MONOTONIC are one clock here (libcore's, framework_services.cpp).
    timestamp->mTimebaseOffset[ExtendedTimestamp::TIMEBASE_BOOTTIME]=0;
    return NO_ERROR;
}

status_t AudioRecord::setInputDevice(audio_port_handle_t deviceId) {
    std::lock_guard<std::mutex> l(mLock);
    // One input is listed: Windows' default capture device.
    if(deviceId!=AUDIO_PORT_HANDLE_NONE && deviceId!=mic::kDeviceId)return BAD_VALUE;
    mSelectedDeviceId=deviceId;return NO_ERROR;
}
audio_port_handle_t AudioRecord::getInputDevice() {
    std::lock_guard<std::mutex> l(mLock);return mSelectedDeviceId;
}
DeviceIdVector AudioRecord::getRoutedDeviceIds() {
    std::lock_guard<std::mutex> l(mLock);
    return mRouted ? DeviceIdVector{mic::kDeviceId} : DeviceIdVector{};
}
status_t AudioRecord::addAudioDeviceCallback(const sp<AudioSystem::AudioDeviceCallback>& callback) {
    if(callback==nullptr)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);
    if(mDeviceCallback==callback)return INVALID_OPERATION;
    mDeviceCallback=callback;return NO_ERROR;
}
status_t AudioRecord::removeAudioDeviceCallback(const sp<AudioSystem::AudioDeviceCallback>& callback) {
    if(callback==nullptr)return BAD_VALUE;
    std::lock_guard<std::mutex> l(mLock);
    if(mDeviceCallback!=callback)return INVALID_OPERATION;
    mDeviceCallback.clear();return NO_ERROR;
}
// Windows does not describe a microphone as Android does. AudioRecord.java
// then makes the description from the routed device.
status_t AudioRecord::getActiveMicrophones(std::vector<media::MicrophoneInfoFw>*) {return INVALID_OPERATION;}
status_t AudioRecord::setPreferredMicrophoneDirection(audio_microphone_direction_t) {return INVALID_OPERATION;}
status_t AudioRecord::setPreferredMicrophoneFieldDimension(float) {return INVALID_OPERATION;}
status_t AudioRecord::shareAudioHistory(const std::string&,int64_t) {return PERMISSION_DENIED;}
void AudioRecord::setLogSessionId(const char* logSessionId) {
    std::lock_guard<std::mutex> l(mLock);mLogSessionId=logSessionId?logSessionId:"";
}

status_t AudioRecord::getMetrics(mediametrics::Item*& item) {
    std::lock_guard<std::mutex> l(mLock);
    if(!mBuffer)return NO_INIT;
    // AudioRecord::MediaMetrics::gather()'s properties (MediaMetricsConstants.h names).
    item=new mediametrics::Item("audiorecord");
    std::lock_guard<std::mutex> g(mBuffer->lock);
    item->setCString("android.media.audiorecord.encoding",std::to_string(mFormat).c_str())
        .setCString("android.media.audiorecord.source",std::to_string(mAttributes.source).c_str())
        .setInt32("android.media.audiorecord.latency",static_cast<int32_t>(1000LL*mFrameCount/mSampleRate))
        .setInt32("android.media.audiorecord.samplerate",static_cast<int32_t>(mSampleRate))
        .setInt32("android.media.audiorecord.channels",static_cast<int32_t>(mChannelCount))
        .setInt64("android.media.audiorecord.channelMask",static_cast<int64_t>(mChannelMask))
        .setInt32("android.media.audiorecord.frameCount",static_cast<int32_t>(mFrameCount))
        .setInt32("android.media.audiorecord.portId",static_cast<int32_t>(mPortId));
    return NO_ERROR;
}

}  // namespace android
