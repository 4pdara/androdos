// SPDX-License-Identifier: Apache-2.0
// libOpenSLES.so for apps' ELF libraries (art/windows/NDK-HOST.md,
// "libOpenSLES.so"): the subset of OpenSL ES 1.0.1 and its Android extensions
// that apps' audio back ends use (SoLoud's in Mindustry, OpenAL Soft's in
// Luanti, mpv's in Aves): an engine, an output mix and PCM audio players fed
// by a buffer queue (SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE or
// SL_DATALOCATOR_BUFFERQUEUE), with their play, buffer queue, volume and
// Android configuration interfaces, played through the host AudioTrack (the
// media host's, audio_track.cpp) as Android's wilhelm plays a buffer queue
// player through libaudioclient's AudioTrack. An audio recorder (the default
// microphone into an SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE of PCM) records
// through the host AudioRecord (audio_record.cpp). The original headers and
// interface IDs are frameworks/wilhelm's (art/framework/opensles-inputs.lock.json).
//
// Not given (an error result, logged once as ANDRODOS_OPENSLES): other data
// sources (URIs, file descriptors, decoding to a buffer queue), other
// recorder sinks, MIDI, LED, vibra, 3D and effects objects. Every interface method
// is called by the app's code in the System V convention, as are the
// callbacks this layer calls (on its player threads, which enter ELF code as
// the engine requires: AndroDosArtVmEnterElfThread).
#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <media/AudioRecord.h>
#include <media/AudioTrack.h>
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "MPH.h"

#define SYSV __attribute__((sysv_abi))

extern const struct SLInterfaceID_ SL_IID_array[MPH_MAX];  // OpenSLES_IID.cpp (original)

// The interface IDs apps import (libOpenSLES.map.txt), as wilhelm's sl_iid.cpp defines them.
extern "C" {
#define ANDRODOS_SL_IIDS(X) X(3DCOMMIT) X(3DDOPPLER) X(3DGROUPING) X(3DLOCATION) X(3DMACROSCOPIC) X(3DSOURCE) \
    X(AUDIODECODERCAPABILITIES) X(AUDIOENCODER) X(AUDIOENCODERCAPABILITIES) X(AUDIOIODEVICECAPABILITIES) X(BASSBOOST) \
    X(BUFFERQUEUE) X(DEVICEVOLUME) X(DYNAMICINTERFACEMANAGEMENT) X(DYNAMICSOURCE) X(EFFECTSEND) X(ENGINE) X(ENGINECAPABILITIES) \
    X(ENVIRONMENTALREVERB) X(EQUALIZER) X(LED) X(METADATAEXTRACTION) X(METADATATRAVERSAL) X(MIDIMESSAGE) X(MIDIMUTESOLO) \
    X(MIDITEMPO) X(MIDITIME) X(MUTESOLO) X(NULL) X(OBJECT) X(OUTPUTMIX) X(PITCH) X(PLAY) X(PLAYBACKRATE) X(PREFETCHSTATUS) \
    X(PRESETREVERB) X(RATEPITCH) X(RECORD) X(SEEK) X(THREADSYNC) X(VIBRA) X(VIRTUALIZER) X(VISUALIZATION) X(VOLUME) \
    X(ANDROIDEFFECT) X(ANDROIDEFFECTCAPABILITIES) X(ANDROIDEFFECTSEND) X(ANDROIDCONFIGURATION) X(ANDROIDSIMPLEBUFFERQUEUE) \
    X(ANDROIDBUFFERQUEUESOURCE) X(ANDROIDACOUSTICECHOCANCELLATION) X(ANDROIDAUTOMATICGAINCONTROL) X(ANDROIDNOISESUPPRESSION)
#define ANDRODOS_SL_IID(name) const SLInterfaceID SL_IID_##name=&SL_IID_array[MPH_##name];
ANDRODOS_SL_IIDS(ANDRODOS_SL_IID)
#undef ANDRODOS_SL_IID
}

namespace {
void line(const char* format,...) {
    char text[512];va_list args;va_start(args,format);std::vsnprintf(text,sizeof text,format,args);va_end(args);
    std::string out=text;out+='\n';
    HANDLE error=GetStdHandle(STD_ERROR_HANDLE);DWORD written=0;
    _lock_file(stderr);std::fflush(stderr);  // the line whole, as every other standard-error writer's (os_bootstrap.cpp)
    if(error && error!=INVALID_HANDLE_VALUE)WriteFile(error,out.data(),static_cast<DWORD>(out.size()),&written,nullptr);
    _unlock_file(stderr);
}
bool same(SLInterfaceID a,SLInterfaceID b){return a && b && (a==b || std::memcmp(a,b,sizeof(*a))==0);}
const char* iid_name(SLInterfaceID id) {
#define ANDRODOS_SL_IID(name) if(same(id,SL_IID_##name))return #name;
    ANDRODOS_SL_IIDS(ANDRODOS_SL_IID)
#undef ANDRODOS_SL_IID
    return "unknown";
}
// A callback into the app's ELF code from a thread of this module.
void enter_elf_thread() {
    using Enter=void (*)();
    static const Enter enter=[]{HMODULE vm=GetModuleHandleW(L"AndroDosArtVm.dll");return vm?reinterpret_cast<Enter>(GetProcAddress(vm,"AndroDosArtVmEnterElfThread")):nullptr;}();
    if(enter)enter();
}

// An interface of an object: its vtable pointer (what the app's handle points
// to) and the object it belongs to.
template<typename V> struct Slot {const V* vtbl=nullptr;void* owner=nullptr;};
template<typename O,typename H> O* owner(H handle){return handle?static_cast<O*>(reinterpret_cast<const Slot<void>*>(handle)->owner):nullptr;}

enum Kind {kEngineObject,kOutputMix,kPlayer,kRecorder};
struct Object {
    Slot<SLObjectItf_> object;Kind kind;SLuint32 state=SL_OBJECT_STATE_UNREALIZED;
    explicit Object(Kind k):kind(k){}
    virtual ~Object()=default;
};
struct Engine;struct Player;
SLresult realize_recorder(Object* object);

// ------------------------------------------------------------- players ---
using SysvBufferQueueCallback=void (SYSV*)(const void* caller,void* context);
using SysvPlayCallback=void (SYSV*)(SLPlayItf caller,void* context,SLuint32 event);
struct Player : Object {
    Slot<SLPlayItf_> play;Slot<SLAndroidSimpleBufferQueueItf_> simple_queue;Slot<SLBufferQueueItf_> queue_itf;
    Slot<SLVolumeItf_> volume;Slot<SLAndroidConfigurationItf_> configuration;
    // The PCM format of the buffers.
    SLuint32 channels=2,rate_hz=44100,bits=16,capacity=1;bool floating=false;
    std::mutex lock;std::condition_variable wake;
    struct Buffer{const void* data;SLuint32 size;uint64_t id;};
    std::deque<Buffer> buffers;uint64_t next_id=1;SLuint32 played=0;   // played: buffers consumed since the last Clear (the queue's index)
    SysvBufferQueueCallback queue_callback=nullptr;void* queue_context=nullptr;const void* queue_caller=nullptr;  // the interface it was registered through
    SysvPlayCallback play_callback=nullptr;void* play_context=nullptr;SLuint32 event_mask=0;
    SLuint32 play_state=SL_PLAYSTATE_STOPPED;uint64_t frames=0;
    SLmillibel level=0;bool muted=false;
    android::sp<android::AudioTrack> track;std::thread worker;bool quit=false;DWORD worker_id=0;
    uint64_t front_id=0;size_t front_done=0;
    Player():Object(kPlayer){}
    void apply_volume() {
        const float gain=muted?0.0f:std::pow(10.0f,static_cast<float>(level)/2000.0f);
        if(track!=nullptr)track->setVolume(gain,gain);
    }
    // Buffers go to the track in order while playing; each consumed buffer
    // is reported to the queue's callback (as wilhelm does after AudioTrack
    // took its last frame).
    void run() {
        worker_id=GetCurrentThreadId();
        for(;;) {
            Buffer buffer{};size_t offset=0;
            {
                std::unique_lock<std::mutex> hold(lock);
                wake.wait(hold,[&]{return quit || (play_state==SL_PLAYSTATE_PLAYING && !buffers.empty());});
                if(quit)return;
                buffer=buffers.front();
                if(front_id!=buffer.id){front_id=buffer.id;front_done=0;}
                offset=front_done;
            }
            // A pause, stop or flush returns the write early: the rest of the
            // buffer is written when playing resumes (or dropped by Clear).
            size_t done=0;
            while(offset+done<buffer.size) {
                const ssize_t n=track->write(static_cast<const uint8_t*>(buffer.data)+offset+done,buffer.size-offset-done,true);
                if(n<=0)break;
                done+=static_cast<size_t>(n);
            }
            SysvBufferQueueCallback callback=nullptr;void* context=nullptr;const void* caller=nullptr;bool partial=false;
            {
                std::lock_guard<std::mutex> hold(lock);
                if(quit)return;
                if(!buffers.empty() && buffers.front().id==buffer.id) {
                    front_done=offset+done;
                    partial=front_done<buffer.size;
                    if(!partial) {
                        buffers.pop_front();++played;front_done=0;
                        const size_t frame_bytes=static_cast<size_t>(channels)*(bits/8);frames+=frame_bytes?buffer.size/frame_bytes:0;
                        callback=queue_callback;context=queue_context;caller=queue_caller;
                    }
                }
            }
            if(partial && !done)Sleep(2);  // the track took nothing (paused or stopped meanwhile): wait for the state
            if(callback){enter_elf_thread();callback(caller,context);}
        }
    }
    ~Player() override {
        {std::lock_guard<std::mutex> hold(lock);quit=true;}
        wake.notify_all();
        if(track!=nullptr){track->stop();track->flush();}
        if(worker.joinable()){if(worker_id==GetCurrentThreadId())worker.detach();else worker.join();}
    }
};
SLresult realize_player(Player* p) {
    using namespace android;
    const audio_format_t format=p->floating?AUDIO_FORMAT_PCM_FLOAT:p->bits==8?AUDIO_FORMAT_PCM_8_BIT:p->bits==32?AUDIO_FORMAT_PCM_32_BIT:AUDIO_FORMAT_PCM_16_BIT;
    const audio_channel_mask_t mask=p->channels==1?AUDIO_CHANNEL_OUT_MONO:AUDIO_CHANNEL_OUT_STEREO;
    sp<AudioTrack> track=sp<AudioTrack>::make();
    const status_t status=track->set(AUDIO_STREAM_MUSIC,p->rate_hz,format,mask,0,AUDIO_OUTPUT_FLAG_NONE,nullptr,0,nullptr,false,
        AUDIO_SESSION_ALLOCATE,AudioTrack::TRANSFER_SYNC);
    if(status!=NO_ERROR || track->initCheck()!=NO_ERROR) {
        line("ANDRODOS_OPENSLES player=failed status=%d rate=%u channels=%u bits=%u float=%d",static_cast<int>(status),p->rate_hz,p->channels,p->bits,p->floating?1:0);
        return SL_RESULT_RESOURCE_ERROR;
    }
    p->track=track;p->apply_volume();
    p->worker=std::thread([p]{p->run();});
    line("ANDRODOS_OPENSLES player=realized rate=%u channels=%u bits=%u float=%d buffers=%u",p->rate_hz,p->channels,p->bits,p->floating?1:0,p->capacity);
    return SL_RESULT_SUCCESS;
}

// ------------------------------------------------------- SLObjectItf ---
SYSV SLresult object_realize(SLObjectItf self,SLboolean) {
    auto* o=owner<Object>(self);if(!o)return SL_RESULT_PARAMETER_INVALID;
    if(o->state!=SL_OBJECT_STATE_UNREALIZED)return SL_RESULT_PRECONDITIONS_VIOLATED;
    SLresult result=SL_RESULT_SUCCESS;
    if(o->kind==kPlayer)result=realize_player(static_cast<Player*>(o));
    if(o->kind==kRecorder)result=realize_recorder(o);
    if(result==SL_RESULT_SUCCESS)o->state=SL_OBJECT_STATE_REALIZED;
    return result;
}
SYSV SLresult object_resume(SLObjectItf self,SLboolean){auto* o=owner<Object>(self);return o?SL_RESULT_PRECONDITIONS_VIOLATED:SL_RESULT_PARAMETER_INVALID;}
SYSV SLresult object_get_state(SLObjectItf self,SLuint32* state) {
    auto* o=owner<Object>(self);if(!o || !state)return SL_RESULT_PARAMETER_INVALID;
    *state=o->state;return SL_RESULT_SUCCESS;
}
struct EngineObject;
SLresult engine_interface(Object* o,SLInterfaceID id,void* out);
SYSV SLresult object_get_interface(SLObjectItf self,const SLInterfaceID id,void* out) {
    auto* o=owner<Object>(self);if(!o || !id || !out)return SL_RESULT_PARAMETER_INVALID;
    if(o->state!=SL_OBJECT_STATE_REALIZED)return SL_RESULT_PRECONDITIONS_VIOLATED;
    if(same(id,SL_IID_OBJECT)){*static_cast<SLObjectItf*>(out)=&o->object.vtbl;return SL_RESULT_SUCCESS;}
    const SLresult result=engine_interface(o,id,out);
    if(result!=SL_RESULT_SUCCESS)line("ANDRODOS_OPENSLES interface=unsupported object=%d id=%s",static_cast<int>(o->kind),iid_name(id));
    return result;
}
SYSV SLresult object_register_callback(SLObjectItf self,slObjectCallback,void*){return owner<Object>(self)?SL_RESULT_SUCCESS:SL_RESULT_PARAMETER_INVALID;}
SYSV void object_abort(SLObjectItf){}
SYSV void object_destroy(SLObjectItf self){delete owner<Object>(self);}
SYSV SLresult object_set_priority(SLObjectItf self,SLint32,SLboolean){return owner<Object>(self)?SL_RESULT_SUCCESS:SL_RESULT_PARAMETER_INVALID;}
SYSV SLresult object_get_priority(SLObjectItf self,SLint32* priority,SLboolean* preemptable) {
    if(!owner<Object>(self) || !priority || !preemptable)return SL_RESULT_PARAMETER_INVALID;
    *priority=SL_PRIORITY_NORMAL;*preemptable=SL_BOOLEAN_FALSE;return SL_RESULT_SUCCESS;
}
SYSV SLresult object_set_loss(SLObjectItf self,SLint16,SLInterfaceID*,SLboolean){return owner<Object>(self)?SL_RESULT_SUCCESS:SL_RESULT_PARAMETER_INVALID;}
template<typename T,typename F> T as(F function){return reinterpret_cast<T>(function);}
const SLObjectItf_ kObject=[]{SLObjectItf_ v{};
    v.Realize=as<decltype(v.Realize)>(&object_realize);v.Resume=as<decltype(v.Resume)>(&object_resume);v.GetState=as<decltype(v.GetState)>(&object_get_state);
    v.GetInterface=as<decltype(v.GetInterface)>(&object_get_interface);v.RegisterCallback=as<decltype(v.RegisterCallback)>(&object_register_callback);
    v.AbortAsyncOperation=as<decltype(v.AbortAsyncOperation)>(&object_abort);v.Destroy=as<decltype(v.Destroy)>(&object_destroy);
    v.SetPriority=as<decltype(v.SetPriority)>(&object_set_priority);v.GetPriority=as<decltype(v.GetPriority)>(&object_get_priority);
    v.SetLossOfControlInterfaces=as<decltype(v.SetLossOfControlInterfaces)>(&object_set_loss);return v;}();

// --------------------------------------------------------- SLPlayItf ---
SYSV SLresult play_set_state(SLPlayItf self,SLuint32 state) {
    auto* p=owner<Player>(self);if(!p)return SL_RESULT_PARAMETER_INVALID;
    if(state!=SL_PLAYSTATE_STOPPED && state!=SL_PLAYSTATE_PAUSED && state!=SL_PLAYSTATE_PLAYING)return SL_RESULT_PARAMETER_INVALID;
    {
        std::lock_guard<std::mutex> hold(p->lock);
        if(p->play_state==state)return SL_RESULT_SUCCESS;
        p->play_state=state;
        if(state==SL_PLAYSTATE_PLAYING)p->track->start();
        else if(state==SL_PLAYSTATE_PAUSED)p->track->pause();
        else {p->track->stop();p->track->flush();p->frames=0;p->front_done=0;}
    }
    p->wake.notify_all();return SL_RESULT_SUCCESS;
}
SYSV SLresult play_get_state(SLPlayItf self,SLuint32* state) {
    auto* p=owner<Player>(self);if(!p || !state)return SL_RESULT_PARAMETER_INVALID;
    std::lock_guard<std::mutex> hold(p->lock);*state=p->play_state;return SL_RESULT_SUCCESS;
}
SYSV SLresult play_get_duration(SLPlayItf self,SLmillisecond* duration){if(!owner<Player>(self) || !duration)return SL_RESULT_PARAMETER_INVALID;*duration=SL_TIME_UNKNOWN;return SL_RESULT_SUCCESS;}
SYSV SLresult play_get_position(SLPlayItf self,SLmillisecond* position) {
    auto* p=owner<Player>(self);if(!p || !position)return SL_RESULT_PARAMETER_INVALID;
    std::lock_guard<std::mutex> hold(p->lock);*position=static_cast<SLmillisecond>(p->rate_hz?p->frames*1000/p->rate_hz:0);return SL_RESULT_SUCCESS;
}
SYSV SLresult play_register_callback(SLPlayItf self,slPlayCallback callback,void* context) {
    auto* p=owner<Player>(self);if(!p)return SL_RESULT_PARAMETER_INVALID;
    std::lock_guard<std::mutex> hold(p->lock);p->play_callback=reinterpret_cast<SysvPlayCallback>(callback);p->play_context=context;return SL_RESULT_SUCCESS;
}
SYSV SLresult play_set_mask(SLPlayItf self,SLuint32 mask){auto* p=owner<Player>(self);if(!p)return SL_RESULT_PARAMETER_INVALID;std::lock_guard<std::mutex> hold(p->lock);p->event_mask=mask;return SL_RESULT_SUCCESS;}
SYSV SLresult play_get_mask(SLPlayItf self,SLuint32* mask){auto* p=owner<Player>(self);if(!p || !mask)return SL_RESULT_PARAMETER_INVALID;std::lock_guard<std::mutex> hold(p->lock);*mask=p->event_mask;return SL_RESULT_SUCCESS;}
// Markers and position updates (play events): accepted, not reported (no
// app of the matrix asks for them; a buffer queue reports progress itself).
SYSV SLresult play_set_marker(SLPlayItf self,SLmillisecond){return owner<Player>(self)?SL_RESULT_SUCCESS:SL_RESULT_PARAMETER_INVALID;}
SYSV SLresult play_clear_marker(SLPlayItf self){return owner<Player>(self)?SL_RESULT_SUCCESS:SL_RESULT_PARAMETER_INVALID;}
SYSV SLresult play_get_marker(SLPlayItf self,SLmillisecond* marker){if(!owner<Player>(self) || !marker)return SL_RESULT_PARAMETER_INVALID;*marker=0;return SL_RESULT_PRECONDITIONS_VIOLATED;}
SYSV SLresult play_set_period(SLPlayItf self,SLmillisecond){return owner<Player>(self)?SL_RESULT_SUCCESS:SL_RESULT_PARAMETER_INVALID;}
SYSV SLresult play_get_period(SLPlayItf self,SLmillisecond* period){if(!owner<Player>(self) || !period)return SL_RESULT_PARAMETER_INVALID;*period=1000;return SL_RESULT_SUCCESS;}
const SLPlayItf_ kPlay=[]{SLPlayItf_ v{};
    v.SetPlayState=as<decltype(v.SetPlayState)>(&play_set_state);v.GetPlayState=as<decltype(v.GetPlayState)>(&play_get_state);
    v.GetDuration=as<decltype(v.GetDuration)>(&play_get_duration);v.GetPosition=as<decltype(v.GetPosition)>(&play_get_position);
    v.RegisterCallback=as<decltype(v.RegisterCallback)>(&play_register_callback);v.SetCallbackEventsMask=as<decltype(v.SetCallbackEventsMask)>(&play_set_mask);
    v.GetCallbackEventsMask=as<decltype(v.GetCallbackEventsMask)>(&play_get_mask);v.SetMarkerPosition=as<decltype(v.SetMarkerPosition)>(&play_set_marker);
    v.ClearMarkerPosition=as<decltype(v.ClearMarkerPosition)>(&play_clear_marker);v.GetMarkerPosition=as<decltype(v.GetMarkerPosition)>(&play_get_marker);
    v.SetPositionUpdatePeriod=as<decltype(v.SetPositionUpdatePeriod)>(&play_set_period);v.GetPositionUpdatePeriod=as<decltype(v.GetPositionUpdatePeriod)>(&play_get_period);return v;}();

// ----------------------------------------------------- buffer queues ---
SLresult queue_enqueue(Player* p,const void* data,SLuint32 size) {
    if(!p || !data || !size)return SL_RESULT_PARAMETER_INVALID;
    {
        std::lock_guard<std::mutex> hold(p->lock);
        if(p->buffers.size()>=p->capacity)return SL_RESULT_BUFFER_INSUFFICIENT;
        p->buffers.push_back({data,size,p->next_id++});
    }
    p->wake.notify_all();return SL_RESULT_SUCCESS;
}
SLresult queue_clear(Player* p) {
    if(!p)return SL_RESULT_PARAMETER_INVALID;
    std::lock_guard<std::mutex> hold(p->lock);p->buffers.clear();p->played=0;p->front_done=0;
    if(p->track!=nullptr && p->play_state!=SL_PLAYSTATE_PLAYING)p->track->flush();
    return SL_RESULT_SUCCESS;
}
SLresult queue_state(Player* p,SLuint32* count,SLuint32* index) {
    if(!p || !count || !index)return SL_RESULT_PARAMETER_INVALID;
    std::lock_guard<std::mutex> hold(p->lock);*count=static_cast<SLuint32>(p->buffers.size());*index=p->played;return SL_RESULT_SUCCESS;
}
SLresult queue_register(Player* p,const void* caller,void* callback,void* context) {
    if(!p)return SL_RESULT_PARAMETER_INVALID;
    std::lock_guard<std::mutex> hold(p->lock);
    if(p->play_state!=SL_PLAYSTATE_STOPPED && p->queue_callback)return SL_RESULT_PRECONDITIONS_VIOLATED;
    p->queue_callback=reinterpret_cast<SysvBufferQueueCallback>(callback);p->queue_context=context;p->queue_caller=caller;return SL_RESULT_SUCCESS;
}
SYSV SLresult simple_enqueue(SLAndroidSimpleBufferQueueItf self,const void* data,SLuint32 size){return queue_enqueue(owner<Player>(self),data,size);}
SYSV SLresult simple_clear(SLAndroidSimpleBufferQueueItf self){return queue_clear(owner<Player>(self));}
SYSV SLresult simple_state(SLAndroidSimpleBufferQueueItf self,SLAndroidSimpleBufferQueueState* state){return state?queue_state(owner<Player>(self),&state->count,&state->index):SL_RESULT_PARAMETER_INVALID;}
SYSV SLresult simple_register(SLAndroidSimpleBufferQueueItf self,slAndroidSimpleBufferQueueCallback callback,void* context){return queue_register(owner<Player>(self),self,reinterpret_cast<void*>(callback),context);}
const SLAndroidSimpleBufferQueueItf_ kSimpleQueue=[]{SLAndroidSimpleBufferQueueItf_ v{};
    v.Enqueue=as<decltype(v.Enqueue)>(&simple_enqueue);v.Clear=as<decltype(v.Clear)>(&simple_clear);
    v.GetState=as<decltype(v.GetState)>(&simple_state);v.RegisterCallback=as<decltype(v.RegisterCallback)>(&simple_register);return v;}();
SYSV SLresult bq_enqueue(SLBufferQueueItf self,const void* data,SLuint32 size){return queue_enqueue(owner<Player>(self),data,size);}
SYSV SLresult bq_clear(SLBufferQueueItf self){return queue_clear(owner<Player>(self));}
SYSV SLresult bq_state(SLBufferQueueItf self,SLBufferQueueState* state){return state?queue_state(owner<Player>(self),&state->count,&state->playIndex):SL_RESULT_PARAMETER_INVALID;}
SYSV SLresult bq_register(SLBufferQueueItf self,slBufferQueueCallback callback,void* context){return queue_register(owner<Player>(self),self,reinterpret_cast<void*>(callback),context);}
const SLBufferQueueItf_ kQueue=[]{SLBufferQueueItf_ v{};
    v.Enqueue=as<decltype(v.Enqueue)>(&bq_enqueue);v.Clear=as<decltype(v.Clear)>(&bq_clear);
    v.GetState=as<decltype(v.GetState)>(&bq_state);v.RegisterCallback=as<decltype(v.RegisterCallback)>(&bq_register);return v;}();

// -------------------------------------------------------- SLVolumeItf ---
SYSV SLresult volume_set_level(SLVolumeItf self,SLmillibel level) {
    auto* p=owner<Player>(self);if(!p || level>0)return SL_RESULT_PARAMETER_INVALID;
    std::lock_guard<std::mutex> hold(p->lock);p->level=level;p->apply_volume();return SL_RESULT_SUCCESS;
}
SYSV SLresult volume_get_level(SLVolumeItf self,SLmillibel* level){auto* p=owner<Player>(self);if(!p || !level)return SL_RESULT_PARAMETER_INVALID;std::lock_guard<std::mutex> hold(p->lock);*level=p->level;return SL_RESULT_SUCCESS;}
SYSV SLresult volume_get_max(SLVolumeItf self,SLmillibel* level){if(!owner<Player>(self) || !level)return SL_RESULT_PARAMETER_INVALID;*level=0;return SL_RESULT_SUCCESS;}
SYSV SLresult volume_set_mute(SLVolumeItf self,SLboolean mute){auto* p=owner<Player>(self);if(!p)return SL_RESULT_PARAMETER_INVALID;std::lock_guard<std::mutex> hold(p->lock);p->muted=mute!=SL_BOOLEAN_FALSE;p->apply_volume();return SL_RESULT_SUCCESS;}
SYSV SLresult volume_get_mute(SLVolumeItf self,SLboolean* mute){auto* p=owner<Player>(self);if(!p || !mute)return SL_RESULT_PARAMETER_INVALID;std::lock_guard<std::mutex> hold(p->lock);*mute=p->muted?SL_BOOLEAN_TRUE:SL_BOOLEAN_FALSE;return SL_RESULT_SUCCESS;}
// Stereo position: not given (SL_RESULT_FEATURE_UNSUPPORTED, as a device without it answers).
SYSV SLresult volume_enable_stereo(SLVolumeItf,SLboolean){return SL_RESULT_FEATURE_UNSUPPORTED;}
SYSV SLresult volume_is_stereo(SLVolumeItf self,SLboolean* enabled){if(!owner<Player>(self) || !enabled)return SL_RESULT_PARAMETER_INVALID;*enabled=SL_BOOLEAN_FALSE;return SL_RESULT_SUCCESS;}
SYSV SLresult volume_set_stereo(SLVolumeItf,SLpermille){return SL_RESULT_FEATURE_UNSUPPORTED;}
SYSV SLresult volume_get_stereo(SLVolumeItf self,SLpermille* position){if(!owner<Player>(self) || !position)return SL_RESULT_PARAMETER_INVALID;*position=0;return SL_RESULT_SUCCESS;}
const SLVolumeItf_ kVolume=[]{SLVolumeItf_ v{};
    v.SetVolumeLevel=as<decltype(v.SetVolumeLevel)>(&volume_set_level);v.GetVolumeLevel=as<decltype(v.GetVolumeLevel)>(&volume_get_level);
    v.GetMaxVolumeLevel=as<decltype(v.GetMaxVolumeLevel)>(&volume_get_max);v.SetMute=as<decltype(v.SetMute)>(&volume_set_mute);
    v.GetMute=as<decltype(v.GetMute)>(&volume_get_mute);v.EnableStereoPosition=as<decltype(v.EnableStereoPosition)>(&volume_enable_stereo);
    v.IsEnabledStereoPosition=as<decltype(v.IsEnabledStereoPosition)>(&volume_is_stereo);v.SetStereoPosition=as<decltype(v.SetStereoPosition)>(&volume_set_stereo);
    v.GetStereoPosition=as<decltype(v.GetStereoPosition)>(&volume_get_stereo);return v;}();

// ------------------------------------------- SLAndroidConfigurationItf ---
// The stream type and performance mode a player asks for before Realize:
// accepted (the host has one output); routing proxies are not given.
SYSV SLresult config_set(SLAndroidConfigurationItf self,const SLchar* key,const void* value,SLuint32 size) {
    if(!owner<Player>(self) || !key || !value || !size)return SL_RESULT_PARAMETER_INVALID;
    return SL_RESULT_SUCCESS;
}
SYSV SLresult config_get(SLAndroidConfigurationItf self,const SLchar* key,SLuint32* size,void*){if(!owner<Player>(self) || !key || !size)return SL_RESULT_PARAMETER_INVALID;return SL_RESULT_PARAMETER_INVALID;}
SYSV SLresult config_acquire_proxy(SLAndroidConfigurationItf,SLuint32,jobject*){return SL_RESULT_FEATURE_UNSUPPORTED;}
SYSV SLresult config_release_proxy(SLAndroidConfigurationItf,SLuint32){return SL_RESULT_FEATURE_UNSUPPORTED;}
const SLAndroidConfigurationItf_ kConfiguration=[]{SLAndroidConfigurationItf_ v{};
    v.SetConfiguration=as<decltype(v.SetConfiguration)>(&config_set);v.GetConfiguration=as<decltype(v.GetConfiguration)>(&config_get);
    v.AcquireJavaProxy=as<decltype(v.AcquireJavaProxy)>(&config_acquire_proxy);v.ReleaseJavaProxy=as<decltype(v.ReleaseJavaProxy)>(&config_release_proxy);return v;}();

// ---------------------------------------------------------- recorders ---
// The app's buffers are filled in order while recording; a full one leaves
// the queue and is reported to its callback. What the microphone gives while
// the queue is empty waits in the AudioRecord's buffer, and is lost when that
// is full, as on Android.
struct Recorder : Object {
    Slot<SLRecordItf_> record;Slot<SLAndroidSimpleBufferQueueItf_> queue;Slot<SLAndroidConfigurationItf_> configuration;
    SLuint32 channels=1,rate_hz=44100,bits=16,capacity=1;bool floating=false;
    SLuint32 preset=SL_ANDROID_RECORDING_PRESET_NONE,performance=SL_ANDROID_PERFORMANCE_LATENCY;
    std::mutex lock;std::condition_variable wake;
    struct Buffer{void* data;SLuint32 size;uint64_t id;};
    std::deque<Buffer> buffers;uint64_t next_id=1;SLuint32 filled=0;size_t front_done=0;
    SysvBufferQueueCallback queue_callback=nullptr;void* queue_context=nullptr;
    SLuint32 state_now=SL_RECORDSTATE_STOPPED,event_mask=0;uint64_t bytes=0;
    android::sp<android::AudioRecord> source;std::thread worker;bool quit=false;DWORD worker_id=0;
    Recorder():Object(kRecorder){}
    size_t frame_bytes() const {return static_cast<size_t>(channels)*(bits/8);}
    void run() {
        worker_id=GetCurrentThreadId();
        std::vector<uint8_t> block(std::max<size_t>(rate_hz/100,1)*frame_bytes());  // 10 ms
        for(;;) {
            uint64_t id=0;size_t want=0;
            {
                std::unique_lock<std::mutex> hold(lock);
                wake.wait(hold,[&]{return quit || (state_now==SL_RECORDSTATE_RECORDING && !buffers.empty());});
                if(quit)return;
                id=buffers.front().id;want=std::min(block.size(),buffers.front().size-front_done);
            }
            // Not into the app's memory directly: it is the app's again after a Clear.
            const ssize_t n=source->read(block.data(),want,true);
            if(n<=0){Sleep(2);continue;}  // stopped meanwhile: wait for the state
            SysvBufferQueueCallback callback=nullptr;void* context=nullptr;
            {
                std::lock_guard<std::mutex> hold(lock);
                if(quit)return;
                if(buffers.empty() || buffers.front().id!=id)continue;
                std::memcpy(static_cast<uint8_t*>(buffers.front().data)+front_done,block.data(),static_cast<size_t>(n));
                front_done+=static_cast<size_t>(n);bytes+=static_cast<uint64_t>(n);
                if(front_done>=buffers.front().size){buffers.pop_front();++filled;front_done=0;callback=queue_callback;context=queue_context;}
            }
            if(callback){enter_elf_thread();callback(&queue.vtbl,context);}
        }
    }
    ~Recorder() override {
        {std::lock_guard<std::mutex> hold(lock);quit=true;}
        wake.notify_all();
        if(source!=nullptr)source->stop();
        if(worker.joinable()){if(worker_id==GetCurrentThreadId())worker.detach();else worker.join();}
    }
};
SLresult realize_recorder(Object* object) {
    using namespace android;
    auto* r=static_cast<Recorder*>(object);
    const audio_format_t format=r->floating?AUDIO_FORMAT_PCM_FLOAT:r->bits==8?AUDIO_FORMAT_PCM_8_BIT:r->bits==32?AUDIO_FORMAT_PCM_32_BIT:AUDIO_FORMAT_PCM_16_BIT;
    const audio_source_t source=r->preset==SL_ANDROID_RECORDING_PRESET_CAMCORDER?AUDIO_SOURCE_CAMCORDER:
        r->preset==SL_ANDROID_RECORDING_PRESET_VOICE_RECOGNITION?AUDIO_SOURCE_VOICE_RECOGNITION:
        r->preset==SL_ANDROID_RECORDING_PRESET_VOICE_COMMUNICATION?AUDIO_SOURCE_VOICE_COMMUNICATION:
        r->preset==SL_ANDROID_RECORDING_PRESET_UNPROCESSED?AUDIO_SOURCE_UNPROCESSED:AUDIO_SOURCE_MIC;
    const audio_channel_mask_t mask=audio_channel_in_mask_from_count(r->channels);
    sp<AudioRecord> record=sp<AudioRecord>::make(AttributionSourceState());
    const status_t status=record->set(source,r->rate_hz,format,mask,0,nullptr,0,false,AUDIO_SESSION_ALLOCATE,AudioRecord::TRANSFER_SYNC);
    if(status!=NO_ERROR || record->initCheck()!=NO_ERROR) {
        line("ANDRODOS_OPENSLES recorder=failed status=%d rate=%u channels=%u bits=%u float=%d",static_cast<int>(status),r->rate_hz,r->channels,r->bits,r->floating?1:0);
        return SL_RESULT_CONTENT_UNSUPPORTED;  // wilhelm's answer, also without the permission
    }
    r->source=record;
    r->worker=std::thread([r]{r->run();});
    line("ANDRODOS_OPENSLES recorder=realized rate=%u channels=%u bits=%u float=%d buffers=%u",r->rate_hz,r->channels,r->bits,r->floating?1:0,r->capacity);
    return SL_RESULT_SUCCESS;
}
SYSV SLresult record_set_state(SLRecordItf self,SLuint32 state) {
    auto* r=owner<Recorder>(self);if(!r)return SL_RESULT_PARAMETER_INVALID;
    if(state!=SL_RECORDSTATE_STOPPED && state!=SL_RECORDSTATE_PAUSED && state!=SL_RECORDSTATE_RECORDING)return SL_RESULT_PARAMETER_INVALID;
    {
        std::lock_guard<std::mutex> hold(r->lock);
        if(r->state_now==state)return SL_RESULT_SUCCESS;
        if(state==SL_RECORDSTATE_RECORDING) {
            const android::status_t status=r->source->start();
            if(status!=android::OK)return status==android::PERMISSION_DENIED?SL_RESULT_PERMISSION_DENIED:SL_RESULT_IO_ERROR;
        } else {
            r->source->stop();
            if(state==SL_RECORDSTATE_STOPPED)r->bytes=0;
        }
        r->state_now=state;
    }
    r->wake.notify_all();return SL_RESULT_SUCCESS;
}
SYSV SLresult record_get_state(SLRecordItf self,SLuint32* state) {
    auto* r=owner<Recorder>(self);if(!r || !state)return SL_RESULT_PARAMETER_INVALID;
    std::lock_guard<std::mutex> hold(r->lock);*state=r->state_now;return SL_RESULT_SUCCESS;
}
SYSV SLresult record_get_position(SLRecordItf self,SLmillisecond* position) {
    auto* r=owner<Recorder>(self);if(!r || !position)return SL_RESULT_PARAMETER_INVALID;
    std::lock_guard<std::mutex> hold(r->lock);*position=static_cast<SLmillisecond>(r->bytes/r->frame_bytes()*1000/r->rate_hz);return SL_RESULT_SUCCESS;
}
SYSV SLresult record_set_mask(SLRecordItf self,SLuint32 mask){auto* r=owner<Recorder>(self);if(!r)return SL_RESULT_PARAMETER_INVALID;std::lock_guard<std::mutex> hold(r->lock);r->event_mask=mask;return SL_RESULT_SUCCESS;}
SYSV SLresult record_get_mask(SLRecordItf self,SLuint32* mask){auto* r=owner<Recorder>(self);if(!r || !mask)return SL_RESULT_PARAMETER_INVALID;std::lock_guard<std::mutex> hold(r->lock);*mask=r->event_mask;return SL_RESULT_SUCCESS;}
// The duration limit, markers and position updates: accepted, not reported, as the player's.
SYSV SLresult record_set_time(SLRecordItf self,SLmillisecond){return owner<Recorder>(self)?SL_RESULT_SUCCESS:SL_RESULT_PARAMETER_INVALID;}
SYSV SLresult record_register_callback(SLRecordItf self,slRecordCallback,void*){return owner<Recorder>(self)?SL_RESULT_SUCCESS:SL_RESULT_PARAMETER_INVALID;}
SYSV SLresult record_clear_marker(SLRecordItf self){return owner<Recorder>(self)?SL_RESULT_SUCCESS:SL_RESULT_PARAMETER_INVALID;}
SYSV SLresult record_get_marker(SLRecordItf self,SLmillisecond* marker){if(!owner<Recorder>(self) || !marker)return SL_RESULT_PARAMETER_INVALID;*marker=0;return SL_RESULT_PRECONDITIONS_VIOLATED;}
SYSV SLresult record_get_period(SLRecordItf self,SLmillisecond* period){if(!owner<Recorder>(self) || !period)return SL_RESULT_PARAMETER_INVALID;*period=1000;return SL_RESULT_SUCCESS;}
const SLRecordItf_ kRecord=[]{SLRecordItf_ v{};
    v.SetRecordState=as<decltype(v.SetRecordState)>(&record_set_state);v.GetRecordState=as<decltype(v.GetRecordState)>(&record_get_state);
    v.SetDurationLimit=as<decltype(v.SetDurationLimit)>(&record_set_time);v.GetPosition=as<decltype(v.GetPosition)>(&record_get_position);
    v.RegisterCallback=as<decltype(v.RegisterCallback)>(&record_register_callback);v.SetCallbackEventsMask=as<decltype(v.SetCallbackEventsMask)>(&record_set_mask);
    v.GetCallbackEventsMask=as<decltype(v.GetCallbackEventsMask)>(&record_get_mask);v.SetMarkerPosition=as<decltype(v.SetMarkerPosition)>(&record_set_time);
    v.ClearMarkerPosition=as<decltype(v.ClearMarkerPosition)>(&record_clear_marker);v.GetMarkerPosition=as<decltype(v.GetMarkerPosition)>(&record_get_marker);
    v.SetPositionUpdatePeriod=as<decltype(v.SetPositionUpdatePeriod)>(&record_set_time);v.GetPositionUpdatePeriod=as<decltype(v.GetPositionUpdatePeriod)>(&record_get_period);return v;}();

SYSV SLresult record_enqueue(SLAndroidSimpleBufferQueueItf self,const void* data,SLuint32 size) {
    auto* r=owner<Recorder>(self);if(!r || !data || !size || size%r->frame_bytes())return SL_RESULT_PARAMETER_INVALID;
    {
        std::lock_guard<std::mutex> hold(r->lock);
        if(r->buffers.size()>=r->capacity)return SL_RESULT_BUFFER_INSUFFICIENT;
        r->buffers.push_back({const_cast<void*>(data),size,r->next_id++});
    }
    r->wake.notify_all();return SL_RESULT_SUCCESS;
}
SYSV SLresult record_clear(SLAndroidSimpleBufferQueueItf self) {
    auto* r=owner<Recorder>(self);if(!r)return SL_RESULT_PARAMETER_INVALID;
    std::lock_guard<std::mutex> hold(r->lock);r->buffers.clear();r->filled=0;r->front_done=0;return SL_RESULT_SUCCESS;
}
SYSV SLresult record_queue_state(SLAndroidSimpleBufferQueueItf self,SLAndroidSimpleBufferQueueState* state) {
    auto* r=owner<Recorder>(self);if(!r || !state)return SL_RESULT_PARAMETER_INVALID;
    std::lock_guard<std::mutex> hold(r->lock);state->count=static_cast<SLuint32>(r->buffers.size());state->index=r->filled;return SL_RESULT_SUCCESS;
}
SYSV SLresult record_queue_register(SLAndroidSimpleBufferQueueItf self,slAndroidSimpleBufferQueueCallback callback,void* context) {
    auto* r=owner<Recorder>(self);if(!r)return SL_RESULT_PARAMETER_INVALID;
    std::lock_guard<std::mutex> hold(r->lock);
    if(r->state_now!=SL_RECORDSTATE_STOPPED)return SL_RESULT_PRECONDITIONS_VIOLATED;
    r->queue_callback=reinterpret_cast<SysvBufferQueueCallback>(callback);r->queue_context=context;return SL_RESULT_SUCCESS;
}
const SLAndroidSimpleBufferQueueItf_ kRecordQueue=[]{SLAndroidSimpleBufferQueueItf_ v{};
    v.Enqueue=as<decltype(v.Enqueue)>(&record_enqueue);v.Clear=as<decltype(v.Clear)>(&record_clear);
    v.GetState=as<decltype(v.GetState)>(&record_queue_state);v.RegisterCallback=as<decltype(v.RegisterCallback)>(&record_queue_register);return v;}();

// The recording preset (the microphone's use) and the performance mode, before Realize.
SYSV SLresult record_config_set(SLAndroidConfigurationItf self,const SLchar* key,const void* value,SLuint32 size) {
    auto* r=owner<Recorder>(self);if(!r || !key || !value)return SL_RESULT_PARAMETER_INVALID;
    const char* name=reinterpret_cast<const char*>(key);
    const bool preset=!std::strcmp(name,reinterpret_cast<const char*>(SL_ANDROID_KEY_RECORDING_PRESET));
    if(!preset && std::strcmp(name,reinterpret_cast<const char*>(SL_ANDROID_KEY_PERFORMANCE_MODE)))return SL_RESULT_PARAMETER_INVALID;
    if(size<sizeof(SLuint32))return SL_RESULT_PARAMETER_INVALID;
    if(r->state!=SL_OBJECT_STATE_UNREALIZED)return SL_RESULT_PRECONDITIONS_VIOLATED;
    SLuint32 number=0;std::memcpy(&number,value,sizeof number);
    if(preset && (number==SL_ANDROID_RECORDING_PRESET_NONE || number>SL_ANDROID_RECORDING_PRESET_UNPROCESSED))return SL_RESULT_PARAMETER_INVALID;
    (preset?r->preset:r->performance)=number;return SL_RESULT_SUCCESS;
}
SYSV SLresult record_config_get(SLAndroidConfigurationItf self,const SLchar* key,SLuint32* size,void* value) {
    auto* r=owner<Recorder>(self);if(!r || !key || !size)return SL_RESULT_PARAMETER_INVALID;
    const char* name=reinterpret_cast<const char*>(key);
    const bool preset=!std::strcmp(name,reinterpret_cast<const char*>(SL_ANDROID_KEY_RECORDING_PRESET));
    if(!preset && std::strcmp(name,reinterpret_cast<const char*>(SL_ANDROID_KEY_PERFORMANCE_MODE)))return SL_RESULT_PARAMETER_INVALID;
    const SLuint32 room=*size;*size=sizeof(SLuint32);
    if(!value)return SL_RESULT_SUCCESS;
    if(room<sizeof(SLuint32))return SL_RESULT_BUFFER_INSUFFICIENT;
    std::memcpy(value,preset?&r->preset:&r->performance,sizeof(SLuint32));return SL_RESULT_SUCCESS;
}
const SLAndroidConfigurationItf_ kRecordConfiguration=[]{SLAndroidConfigurationItf_ v{};
    v.SetConfiguration=as<decltype(v.SetConfiguration)>(&record_config_set);v.GetConfiguration=as<decltype(v.GetConfiguration)>(&record_config_get);
    v.AcquireJavaProxy=as<decltype(v.AcquireJavaProxy)>(&config_acquire_proxy);v.ReleaseJavaProxy=as<decltype(v.ReleaseJavaProxy)>(&config_release_proxy);return v;}();
bool recorder_interface(SLInterfaceID id) {
    return same(id,SL_IID_RECORD) || same(id,SL_IID_ANDROIDSIMPLEBUFFERQUEUE) || same(id,SL_IID_ANDROIDCONFIGURATION) || same(id,SL_IID_OBJECT);
}

// ------------------------------------------------------------ objects ---
struct Engine : Object {Slot<SLEngineItf_> engine;Engine():Object(kEngineObject){}};
struct OutputMix : Object {OutputMix():Object(kOutputMix){}};
SLresult engine_interface(Object* o,SLInterfaceID id,void* out) {
    if(o->kind==kEngineObject && same(id,SL_IID_ENGINE)){*static_cast<SLEngineItf*>(out)=&static_cast<Engine*>(o)->engine.vtbl;return SL_RESULT_SUCCESS;}
    if(o->kind==kRecorder) {
        auto* r=static_cast<Recorder*>(o);
        if(same(id,SL_IID_RECORD)){*static_cast<SLRecordItf*>(out)=&r->record.vtbl;return SL_RESULT_SUCCESS;}
        if(same(id,SL_IID_ANDROIDSIMPLEBUFFERQUEUE)){*static_cast<SLAndroidSimpleBufferQueueItf*>(out)=&r->queue.vtbl;return SL_RESULT_SUCCESS;}
        if(same(id,SL_IID_ANDROIDCONFIGURATION)){*static_cast<SLAndroidConfigurationItf*>(out)=&r->configuration.vtbl;return SL_RESULT_SUCCESS;}
        return SL_RESULT_FEATURE_UNSUPPORTED;
    }
    if(o->kind!=kPlayer)return SL_RESULT_FEATURE_UNSUPPORTED;
    auto* p=static_cast<Player*>(o);
    if(same(id,SL_IID_PLAY)){*static_cast<SLPlayItf*>(out)=&p->play.vtbl;return SL_RESULT_SUCCESS;}
    if(same(id,SL_IID_ANDROIDSIMPLEBUFFERQUEUE)){*static_cast<SLAndroidSimpleBufferQueueItf*>(out)=&p->simple_queue.vtbl;return SL_RESULT_SUCCESS;}
    if(same(id,SL_IID_BUFFERQUEUE)){*static_cast<SLBufferQueueItf*>(out)=&p->queue_itf.vtbl;return SL_RESULT_SUCCESS;}
    if(same(id,SL_IID_VOLUME)){*static_cast<SLVolumeItf*>(out)=&p->volume.vtbl;return SL_RESULT_SUCCESS;}
    if(same(id,SL_IID_ANDROIDCONFIGURATION)){*static_cast<SLAndroidConfigurationItf*>(out)=&p->configuration.vtbl;return SL_RESULT_SUCCESS;}
    return SL_RESULT_FEATURE_UNSUPPORTED;
}
bool player_interface(SLInterfaceID id) {
    return same(id,SL_IID_PLAY) || same(id,SL_IID_ANDROIDSIMPLEBUFFERQUEUE) || same(id,SL_IID_BUFFERQUEUE) || same(id,SL_IID_VOLUME) ||
           same(id,SL_IID_ANDROIDCONFIGURATION) || same(id,SL_IID_OBJECT);
}
void init_object(Object* o){o->object.vtbl=&kObject;o->object.owner=o;}
void unsupported(const char* what) {
    static std::mutex lock;static std::string seen;
    std::lock_guard<std::mutex> hold(lock);
    if(seen.find(std::string("|")+what+"|")!=std::string::npos)return;
    seen+=std::string("|")+what+"|";line("ANDRODOS_OPENSLES unsupported=%s",what);
}
SYSV SLresult engine_create_audio_player(SLEngineItf self,SLObjectItf* out,SLDataSource* source,SLDataSink* sink,SLuint32 count,const SLInterfaceID* ids,const SLboolean* required) {
    if(!owner<Engine>(self) || !out || !source || !sink || !source->pLocator || !source->pFormat || !sink->pLocator || (count && (!ids || !required)))return SL_RESULT_PARAMETER_INVALID;
    const SLuint32 locator=*static_cast<const SLuint32*>(source->pLocator),format=*static_cast<const SLuint32*>(source->pFormat);
    if(locator!=SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE && locator!=SL_DATALOCATOR_BUFFERQUEUE){unsupported("audio-player-source");return SL_RESULT_CONTENT_UNSUPPORTED;}
    if(*static_cast<const SLuint32*>(sink->pLocator)!=SL_DATALOCATOR_OUTPUTMIX){unsupported("audio-player-sink");return SL_RESULT_CONTENT_UNSUPPORTED;}
    auto* p=new Player;init_object(p);
    p->capacity=static_cast<const SLDataLocator_BufferQueue*>(source->pLocator)->numBuffers;
    if(format==SL_DATAFORMAT_PCM || format==SL_ANDROID_DATAFORMAT_PCM_EX) {
        const auto* pcm=static_cast<const SLDataFormat_PCM*>(source->pFormat);
        p->channels=pcm->numChannels;p->rate_hz=pcm->samplesPerSec/1000;p->bits=pcm->bitsPerSample;
        if(format==SL_ANDROID_DATAFORMAT_PCM_EX)p->floating=static_cast<const SLAndroidDataFormat_PCM_EX*>(source->pFormat)->representation==SL_ANDROID_PCM_REPRESENTATION_FLOAT;
        if(pcm->endianness!=SL_BYTEORDER_LITTLEENDIAN && p->bits>8){delete p;unsupported("big-endian-pcm");return SL_RESULT_CONTENT_UNSUPPORTED;}
    } else {delete p;unsupported("audio-player-format");return SL_RESULT_CONTENT_UNSUPPORTED;}
    if(p->channels<1 || p->channels>2 || !p->rate_hz || p->rate_hz>192000 || !p->capacity || (p->bits!=8 && p->bits!=16 && p->bits!=32) || (p->floating && p->bits!=32)) {
        line("ANDRODOS_OPENSLES player=unsupported-format channels=%u rate=%u bits=%u",p->channels,p->rate_hz,p->bits);delete p;return SL_RESULT_CONTENT_UNSUPPORTED;
    }
    for(SLuint32 i=0;i<count;++i)if(required[i] && !player_interface(ids[i])) {
        line("ANDRODOS_OPENSLES interface=unsupported object=player id=%s",iid_name(ids[i]));delete p;return SL_RESULT_FEATURE_UNSUPPORTED;
    }
    p->play.vtbl=&kPlay;p->play.owner=p;p->simple_queue.vtbl=&kSimpleQueue;p->simple_queue.owner=p;p->queue_itf.vtbl=&kQueue;p->queue_itf.owner=p;
    p->volume.vtbl=&kVolume;p->volume.owner=p;p->configuration.vtbl=&kConfiguration;p->configuration.owner=p;
    *out=&p->object.vtbl;return SL_RESULT_SUCCESS;
}
SYSV SLresult engine_create_output_mix(SLEngineItf self,SLObjectItf* out,SLuint32 count,const SLInterfaceID* ids,const SLboolean* required) {
    if(!owner<Engine>(self) || !out || (count && (!ids || !required)))return SL_RESULT_PARAMETER_INVALID;
    for(SLuint32 i=0;i<count;++i)if(required[i] && !same(ids[i],SL_IID_OBJECT)){line("ANDRODOS_OPENSLES interface=unsupported object=output-mix id=%s",iid_name(ids[i]));return SL_RESULT_FEATURE_UNSUPPORTED;}
    auto* mix=new OutputMix;init_object(mix);*out=&mix->object.vtbl;return SL_RESULT_SUCCESS;
}
SYSV SLresult engine_unsupported_object(SLEngineItf,SLObjectItf*){unsupported("object-kind");return SL_RESULT_FEATURE_UNSUPPORTED;}
SYSV SLresult engine_create_audio_recorder(SLEngineItf self,SLObjectItf* out,SLDataSource* source,SLDataSink* sink,SLuint32 count,const SLInterfaceID* ids,const SLboolean* required) {
    if(!owner<Engine>(self) || !out || !source || !sink || !source->pLocator || !sink->pLocator || !sink->pFormat || (count && (!ids || !required)))return SL_RESULT_PARAMETER_INVALID;
    const auto* device=static_cast<const SLDataLocator_IODevice*>(source->pLocator);
    if(device->locatorType!=SL_DATALOCATOR_IODEVICE || device->deviceType!=SL_IODEVICE_AUDIOINPUT || device->deviceID!=SL_DEFAULTDEVICEID_AUDIOINPUT) {
        unsupported("audio-recorder-source");return SL_RESULT_CONTENT_UNSUPPORTED;
    }
    const auto* locator=static_cast<const SLDataLocator_AndroidSimpleBufferQueue*>(sink->pLocator);
    const SLuint32 format=*static_cast<const SLuint32*>(sink->pFormat);
    if(locator->locatorType!=SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE || (format!=SL_DATAFORMAT_PCM && format!=SL_ANDROID_DATAFORMAT_PCM_EX)) {
        unsupported("audio-recorder-sink");return SL_RESULT_CONTENT_UNSUPPORTED;
    }
    const auto* pcm=static_cast<const SLDataFormat_PCM*>(sink->pFormat);
    const bool floating=format==SL_ANDROID_DATAFORMAT_PCM_EX && static_cast<const SLAndroidDataFormat_PCM_EX*>(sink->pFormat)->representation==SL_ANDROID_PCM_REPRESENTATION_FLOAT;
    const SLuint32 rate=pcm->samplesPerSec/1000,bits=pcm->bitsPerSample;
    if(pcm->numChannels<1 || pcm->numChannels>2 || rate<8000 || rate>192000 || !locator->numBuffers || (bits!=8 && bits!=16 && bits!=32) || (floating && bits!=32) ||
       (bits>8 && pcm->endianness!=SL_BYTEORDER_LITTLEENDIAN)) {
        line("ANDRODOS_OPENSLES recorder=unsupported-format channels=%u rate=%u bits=%u",pcm->numChannels,rate,bits);return SL_RESULT_CONTENT_UNSUPPORTED;
    }
    for(SLuint32 i=0;i<count;++i)if(required[i] && !recorder_interface(ids[i])) {
        line("ANDRODOS_OPENSLES interface=unsupported object=recorder id=%s",iid_name(ids[i]));return SL_RESULT_FEATURE_UNSUPPORTED;
    }
    auto* r=new Recorder;init_object(r);
    r->channels=pcm->numChannels;r->rate_hz=rate;r->bits=bits;r->floating=floating;r->capacity=locator->numBuffers;
    r->record.vtbl=&kRecord;r->record.owner=r;r->queue.vtbl=&kRecordQueue;r->queue.owner=r;r->configuration.vtbl=&kRecordConfiguration;r->configuration.owner=r;
    *out=&r->object.vtbl;return SL_RESULT_SUCCESS;
}
SYSV SLresult engine_query_num_interfaces(SLEngineItf self,SLuint32 object_id,SLuint32* count) {
    if(!owner<Engine>(self) || !count)return SL_RESULT_PARAMETER_INVALID;
    *count=object_id==SL_OBJECTID_AUDIOPLAYER?6:object_id==SL_OBJECTID_AUDIORECORDER?4:object_id==SL_OBJECTID_ENGINE?2:object_id==SL_OBJECTID_OUTPUTMIX?1:0;
    return *count?SL_RESULT_SUCCESS:SL_RESULT_FEATURE_UNSUPPORTED;
}
SYSV SLresult engine_query_interfaces(SLEngineItf self,SLuint32 object_id,SLuint32 index,SLInterfaceID* id) {
    if(!owner<Engine>(self) || !id)return SL_RESULT_PARAMETER_INVALID;
    const SLInterfaceID player[]={SL_IID_OBJECT,SL_IID_PLAY,SL_IID_ANDROIDSIMPLEBUFFERQUEUE,SL_IID_BUFFERQUEUE,SL_IID_VOLUME,SL_IID_ANDROIDCONFIGURATION};
    const SLInterfaceID engine[]={SL_IID_OBJECT,SL_IID_ENGINE};
    const SLInterfaceID recorder[]={SL_IID_OBJECT,SL_IID_RECORD,SL_IID_ANDROIDSIMPLEBUFFERQUEUE,SL_IID_ANDROIDCONFIGURATION};
    if(object_id==SL_OBJECTID_AUDIOPLAYER && index<6){*id=player[index];return SL_RESULT_SUCCESS;}
    if(object_id==SL_OBJECTID_AUDIORECORDER && index<4){*id=recorder[index];return SL_RESULT_SUCCESS;}
    if(object_id==SL_OBJECTID_ENGINE && index<2){*id=engine[index];return SL_RESULT_SUCCESS;}
    if(object_id==SL_OBJECTID_OUTPUTMIX && index<1){*id=SL_IID_OBJECT;return SL_RESULT_SUCCESS;}
    return SL_RESULT_PARAMETER_INVALID;
}
SYSV SLresult engine_query_num_extensions(SLEngineItf self,SLuint32* count){if(!owner<Engine>(self) || !count)return SL_RESULT_PARAMETER_INVALID;*count=0;return SL_RESULT_SUCCESS;}
SYSV SLresult engine_query_extension(SLEngineItf,SLuint32,SLchar*,SLint16*){return SL_RESULT_PARAMETER_INVALID;}
SYSV SLresult engine_is_extension(SLEngineItf self,const SLchar* name,SLboolean* supported){if(!owner<Engine>(self) || !name || !supported)return SL_RESULT_PARAMETER_INVALID;*supported=SL_BOOLEAN_FALSE;return SL_RESULT_SUCCESS;}
const SLEngineItf_ kEngine=[]{SLEngineItf_ v{};
    v.CreateLEDDevice=as<decltype(v.CreateLEDDevice)>(&engine_unsupported_object);v.CreateVibraDevice=as<decltype(v.CreateVibraDevice)>(&engine_unsupported_object);
    v.CreateAudioPlayer=as<decltype(v.CreateAudioPlayer)>(&engine_create_audio_player);v.CreateAudioRecorder=as<decltype(v.CreateAudioRecorder)>(&engine_create_audio_recorder);
    v.CreateMidiPlayer=as<decltype(v.CreateMidiPlayer)>(&engine_unsupported_object);v.CreateListener=as<decltype(v.CreateListener)>(&engine_unsupported_object);
    v.Create3DGroup=as<decltype(v.Create3DGroup)>(&engine_unsupported_object);v.CreateOutputMix=as<decltype(v.CreateOutputMix)>(&engine_create_output_mix);
    v.CreateMetadataExtractor=as<decltype(v.CreateMetadataExtractor)>(&engine_unsupported_object);v.CreateExtensionObject=as<decltype(v.CreateExtensionObject)>(&engine_unsupported_object);
    v.QueryNumSupportedInterfaces=as<decltype(v.QueryNumSupportedInterfaces)>(&engine_query_num_interfaces);
    v.QuerySupportedInterfaces=as<decltype(v.QuerySupportedInterfaces)>(&engine_query_interfaces);
    v.QueryNumSupportedExtensions=as<decltype(v.QueryNumSupportedExtensions)>(&engine_query_num_extensions);
    v.QuerySupportedExtension=as<decltype(v.QuerySupportedExtension)>(&engine_query_extension);
    v.IsExtensionSupported=as<decltype(v.IsExtensionSupported)>(&engine_is_extension);return v;}();

// ---------------------------------------------------- global functions ---
SYSV SLresult sl_create_engine(SLObjectItf* out,SLuint32 options,const SLEngineOption* option_list,SLuint32 count,const SLInterfaceID* ids,const SLboolean* required) {
    if(!out || (options && !option_list) || (count && (!ids || !required)))return SL_RESULT_PARAMETER_INVALID;
    for(SLuint32 i=0;i<count;++i)if(required[i] && !same(ids[i],SL_IID_ENGINE) && !same(ids[i],SL_IID_OBJECT)) {
        line("ANDRODOS_OPENSLES interface=unsupported object=engine id=%s",iid_name(ids[i]));return SL_RESULT_FEATURE_UNSUPPORTED;
    }
    auto* engine=new Engine;init_object(engine);engine->engine.vtbl=&kEngine;engine->engine.owner=engine;
    *out=&engine->object.vtbl;
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))line("ANDRODOS_OPENSLES engine=created");
    return SL_RESULT_SUCCESS;
}
SYSV SLresult sl_query_num_engine_interfaces(SLuint32* count){if(!count)return SL_RESULT_PARAMETER_INVALID;*count=2;return SL_RESULT_SUCCESS;}
SYSV SLresult sl_query_engine_interfaces(SLuint32 index,SLInterfaceID* id) {
    if(!id || index>1)return SL_RESULT_PARAMETER_INVALID;
    *id=index==0?SL_IID_OBJECT:SL_IID_ENGINE;return SL_RESULT_SUCCESS;
}
}  // namespace

// libOpenSLES.so's exports for apps' ELF libraries (app_native.cpp): the
// System V functions and the addresses of the interface ID variables.
extern "C" __declspec(dllexport) void* AndroDosOpenSlesSymbol(const char* name) {
    if(!name)return nullptr;
    if(!std::strcmp(name,"slCreateEngine"))return reinterpret_cast<void*>(&sl_create_engine);
    if(!std::strcmp(name,"slQueryNumSupportedEngineInterfaces"))return reinterpret_cast<void*>(&sl_query_num_engine_interfaces);
    if(!std::strcmp(name,"slQuerySupportedEngineInterfaces"))return reinterpret_cast<void*>(&sl_query_engine_interfaces);
#define ANDRODOS_SL_IID(id) if(!std::strcmp(name,"SL_IID_" #id))return const_cast<void*>(static_cast<const void*>(&SL_IID_##id));
    ANDRODOS_SL_IIDS(ANDRODOS_SL_IID)
#undef ANDRODOS_SL_IID
    return nullptr;
}
