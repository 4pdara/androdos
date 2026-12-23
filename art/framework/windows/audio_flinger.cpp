// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows) host audio server (audio_host.h, art/framework/MEDIA-HOST.md):
// AudioFlinger's playback-thread role for the app's process. One mixer
// thread takes the frames each active track holds, converts them to float
// stereo at the 48 kHz output rate (linear interpolation when the track's
// rate differs; exact copies when it matches), applies the track volume,
// mixes and hands 16-bit stereo frames to the renderer every 10 ms:
//  - WASAPI shared mode on the default render endpoint, activated as an
//    AppContainer app does (ActivateAudioInterfaceAsync on the default render
//    device interface), else through the MMDevice enumerator; Windows'
//    engine converts the rate and format (AUTOCONVERTPCM). Rendering needs no
//    AppContainer capability (only capture does).
//  - without an endpoint (hosted CI runners have no audio device): a capture
//    sink that keeps the same 48 kHz clock and records what it received.
// An endpoint that goes away is followed by the capture sink's clock and by
// Windows' next default endpoint, opened on a thread of its own (Devices;
// audio_output.h has the part that decides).
// Each track's consumed bytes and the renderer's track-carrying frames are
// hashed (SHA-256) and printed, so a test can prove that the samples the app
// wrote reached the renderer unchanged.
#include <windows.h>
#include <objbase.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <time.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <string>
#include <jni.h>
#include "audio_host.h"
#include "audio_output.h"
#include "timer_resolution.h"

JavaVM* AndroDosAudioJavaVm();  // audio_runtime.cpp

namespace androdos::audio {

// ---------------------------------------------------------------- SHA-256
namespace {
constexpr uint32_t K[64]={
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
inline uint32_t rotr(uint32_t x,int n){return (x>>n)|(x<<(32-n));}
}
void Sha256::reset() {
    static constexpr uint32_t init[8]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    std::memcpy(h,init,sizeof(h));bytes=0;used=0;
}
void Sha256::block(const uint8_t* p) {
    uint32_t w[64];
    for(int i=0;i<16;++i)w[i]=(uint32_t(p[4*i])<<24)|(uint32_t(p[4*i+1])<<16)|(uint32_t(p[4*i+2])<<8)|p[4*i+3];
    for(int i=16;i<64;++i){
        const uint32_t s0=rotr(w[i-15],7)^rotr(w[i-15],18)^(w[i-15]>>3),s1=rotr(w[i-2],17)^rotr(w[i-2],19)^(w[i-2]>>10);
        w[i]=w[i-16]+s0+w[i-7]+s1;
    }
    uint32_t a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],k=h[7];
    for(int i=0;i<64;++i){
        const uint32_t t1=k+(rotr(e,6)^rotr(e,11)^rotr(e,25))+((e&f)^(~e&g))+K[i]+w[i];
        const uint32_t t2=(rotr(a,2)^rotr(a,13)^rotr(a,22))+((a&b)^(a&c)^(b&c));
        k=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;
    }
    h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;h[4]+=e;h[5]+=f;h[6]+=g;h[7]+=k;
}
void Sha256::update(const void* data,size_t length) {
    const auto* p=static_cast<const uint8_t*>(data);bytes+=length;
    while(length){
        const size_t take=std::min(length,sizeof(buffer)-used);
        std::memcpy(buffer+used,p,take);used+=take;p+=take;length-=take;
        if(used==sizeof(buffer)){block(buffer);used=0;}
    }
}
std::string Sha256::hex() {
    const uint64_t bits=bytes*8;const uint8_t one=0x80,zero=0;
    update(&one,1);while(used!=56)update(&zero,1);
    uint8_t length[8];for(int i=0;i<8;++i)length[i]=static_cast<uint8_t>(bits>>(56-8*i));
    update(length,8);
    static const char digits[]="0123456789abcdef";std::string out;
    for(uint32_t v:h)for(int i=28;i>=0;i-=4)out+=digits[(v>>i)&15];
    reset();return out;
}

// ---------------------------------------------------------------- helpers
int64_t monotonicNanos() {
    // libcore's System.nanoTime and SystemClock (framework_services.cpp) use
    // CLOCK_MONOTONIC: timestamps given to the app are in the same clock.
    timespec now{};clock_gettime(CLOCK_MONOTONIC,&now);
    return static_cast<int64_t>(now.tv_sec)*INT64_C(1000000000)+now.tv_nsec;
}
size_t bytesPerSample(audio_format_t format) {
    switch(format){
    case AUDIO_FORMAT_PCM_8_BIT:return 1;
    case AUDIO_FORMAT_PCM_16_BIT:return 2;
    case AUDIO_FORMAT_PCM_24_BIT_PACKED:return 3;
    case AUDIO_FORMAT_PCM_32_BIT:case AUDIO_FORMAT_PCM_8_24_BIT:case AUDIO_FORMAT_PCM_FLOAT:return 4;
    default:return 0;
    }
}

namespace {
float sample(audio_format_t format,const uint8_t* p) {
    switch(format){
    case AUDIO_FORMAT_PCM_8_BIT:return (static_cast<int>(p[0])-128)/128.0f;
    case AUDIO_FORMAT_PCM_16_BIT:{int16_t v;std::memcpy(&v,p,2);return v/32768.0f;}
    case AUDIO_FORMAT_PCM_24_BIT_PACKED:{int32_t v=(int32_t(p[0])<<8)|(int32_t(p[1])<<16)|(int32_t(p[2])<<24);return (v>>8)/8388608.0f;}
    case AUDIO_FORMAT_PCM_32_BIT:{int32_t v;std::memcpy(&v,p,4);return static_cast<float>(v/2147483648.0);}
    case AUDIO_FORMAT_PCM_8_24_BIT:{int32_t v;std::memcpy(&v,p,4);v=(v<<8)>>8;return v/8388608.0f;}
    case AUDIO_FORMAT_PCM_FLOAT:{float v;std::memcpy(&v,p,4);return std::isfinite(v)?v:0.0f;}
    default:return 0.0f;
    }
}

// ---------------------------------------------------------------- renderers
// IIDs spelled out (the MinGW import libraries do not all carry them).
constexpr GUID kAudioClient={0x1cb9ad4c,0xdbfa,0x4c32,{0xb1,0x78,0xc2,0xf5,0x68,0xa7,0x03,0xb2}};
constexpr GUID kRenderClient={0xf294acfc,0x3146,0x4483,{0xa7,0xbf,0xad,0xdc,0xa7,0xc2,0x60,0xe2}};
constexpr GUID kDeviceEnumeratorClass={0xbcde0395,0xe52f,0x467c,{0x8e,0x3d,0xc4,0x57,0x92,0x91,0x69,0x2e}};
constexpr GUID kDeviceEnumerator={0xa95664d2,0x9614,0x4f35,{0xa7,0x46,0xde,0x8d,0xb6,0x36,0x17,0xe6}};
constexpr GUID kCompletionHandler={0x41d949ab,0x9862,0x444a,{0x80,0xf6,0xc2,0x61,0x33,0x4d,0xa5,0xeb}};
constexpr GUID kAgileObject={0x94ea2b94,0xe9cc,0x49e0,{0xc0,0xff,0xee,0x64,0xca,0x8f,0x5b,0x90}};
constexpr GUID kNotificationClient={0x7991eec9,0x7e89,0x4d85,{0x83,0x90,0x6c,0x70,0x3c,0xec,0x60,0xc0}};
constexpr PROPERTYKEY kFormFactor={{0x1da5d803,0xd492,0x4edd,{0x8c,0x23,0xe0,0xc0,0xff,0xee,0x7f,0x0e}},0};  // PKEY_AudioEndpoint_FormFactor
constexpr GUID kUnknown={0x00000000,0x0000,0x0000,{0xc0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};

// The completion handler ActivateAudioInterfaceAsync calls (agile: any thread).
class Activation final : public IActivateAudioInterfaceCompletionHandler {
public:
    HANDLE done=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    ~Activation(){if(done)CloseHandle(done);}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if(!out)return E_POINTER;
        if(IsEqualGUID(id,kUnknown) || IsEqualGUID(id,kCompletionHandler) || IsEqualGUID(id,kAgileObject)){*out=this;AddRef();return S_OK;}
        *out=nullptr;return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return ++refs;}
    ULONG STDMETHODCALLTYPE Release() override {const ULONG left=--refs;if(!left)delete this;return left;}
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation*) override {SetEvent(done);return S_OK;}
private:
    std::atomic<ULONG> refs{1};
};
using ActivateAsync=HRESULT (WINAPI*)(LPCWSTR,REFIID,PROPVARIANT*,IActivateAudioInterfaceCompletionHandler*,IActivateAudioInterfaceAsyncOperation**);

// A WASAPI shared-mode stream on an endpoint. Any failure means that the
// endpoint is gone (AUDCLNT_E_DEVICE_INVALIDATED, the audio service stopped).
class WasapiEndpoint final : public Endpoint {
public:
    // What each step answered (0 = S_OK; 1 = not tried).
    struct Steps{HRESULT activate=1,enumerator=1,endpoint=1,initialize=1,service=1;};

    // Windows' default endpoint now, or null.
    static std::unique_ptr<Endpoint> open(Steps& steps) {
        IAudioClient* client=activateDefault(steps);
        if(!client)client=enumerateDefault(steps);
        if(!client)return nullptr;
        IAudioRenderClient* render=nullptr;UINT32 frames=0;
        WAVEFORMATEX format{};format.wFormatTag=WAVE_FORMAT_PCM;format.nChannels=kOutputChannels;format.nSamplesPerSec=kOutputRate;
        format.wBitsPerSample=16;format.nBlockAlign=format.nChannels*2;format.nAvgBytesPerSec=format.nSamplesPerSec*format.nBlockAlign;
        constexpr DWORD flags=AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM|AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        steps.initialize=client->Initialize(AUDCLNT_SHAREMODE_SHARED,flags,REFERENCE_TIME(kOutputLatencyMs)*10000,0,&format,nullptr);
        if(SUCCEEDED(steps.initialize))steps.initialize=client->GetBufferSize(&frames);
        if(SUCCEEDED(steps.initialize))steps.service=client->GetService(kRenderClient,reinterpret_cast<void**>(&render));
        if(SUCCEEDED(steps.initialize) && SUCCEEDED(steps.service) && render && frames>=kOutputPeriodFrames)
            return std::unique_ptr<Endpoint>(new WasapiEndpoint(client,render,frames));
        if(render)render->Release();
        client->Release();
        return nullptr;
    }
    ~WasapiEndpoint() override {
        client->Stop();render->Release();client->Release();
        if(FAILED(result)){
            std::fprintf(stderr,"ANDRODOS_AUDIO_DEVICE failed=0x%08lx\n",static_cast<unsigned long>(result));std::fflush(stderr);
        }
    }
    size_t bufferFrames() const override {return buffer;}
    bool start() override {return ok(client->Start());}
    void stop() override {client->Stop();client->Reset();}  // gone meanwhile: the next start finds it
    bool queued(size_t& frames) override {
        UINT32 padding=0;if(!ok(client->GetCurrentPadding(&padding)))return false;
        frames=padding;return true;
    }
    bool write(const int16_t* frames,size_t count) override {
        BYTE* target=nullptr;
        if(!ok(render->GetBuffer(static_cast<UINT32>(count),&target)))return false;
        std::memcpy(target,frames,count*kOutputChannels*sizeof(int16_t));
        return ok(render->ReleaseBuffer(static_cast<UINT32>(count),0));
    }
private:
    WasapiEndpoint(IAudioClient* c,IAudioRenderClient* r,UINT32 frames):client(c),render(r),buffer(frames){}
    bool ok(HRESULT hr){if(FAILED(hr))result=hr;return SUCCEEDED(hr);}

    static IAudioClient* activateDefault(Steps& steps) {
        HRESULT& activate=steps.activate;
        HMODULE module=LoadLibraryExW(L"mmdevapi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        auto function=module?reinterpret_cast<ActivateAsync>(reinterpret_cast<void*>(GetProcAddress(module,"ActivateAudioInterfaceAsync"))):nullptr;
        if(!function){activate=HRESULT_FROM_WIN32(GetLastError());return nullptr;}
        auto* handler=new Activation();IActivateAudioInterfaceAsyncOperation* operation=nullptr;
        // The default render device interface (DEVINTERFACE_AUDIO_RENDER): follows Windows' default.
        activate=function(L"{E6327CAD-DCEC-4949-AE8A-991E976A79D2}",kAudioClient,nullptr,handler,&operation);
        IAudioClient* result=nullptr;
        if(SUCCEEDED(activate)){
            if(WaitForSingleObject(handler->done,5000)!=WAIT_OBJECT_0)activate=HRESULT_FROM_WIN32(WAIT_TIMEOUT);
            else{
                HRESULT status=E_FAIL;IUnknown* unknown=nullptr;
                activate=operation->GetActivateResult(&status,&unknown);
                if(SUCCEEDED(activate))activate=status;
                if(SUCCEEDED(activate) && unknown)activate=unknown->QueryInterface(kAudioClient,reinterpret_cast<void**>(&result));
                if(unknown)unknown->Release();
            }
        }
        if(operation)operation->Release();
        handler->Release();
        return result;
    }
    static IAudioClient* enumerateDefault(Steps& steps) {
        IMMDeviceEnumerator* devices=nullptr;IMMDevice* device=nullptr;IAudioClient* result=nullptr;
        steps.enumerator=CoCreateInstance(kDeviceEnumeratorClass,nullptr,CLSCTX_ALL,kDeviceEnumerator,reinterpret_cast<void**>(&devices));
        if(SUCCEEDED(steps.enumerator)){
            steps.endpoint=devices->GetDefaultAudioEndpoint(eRender,eConsole,&device);
            if(SUCCEEDED(steps.endpoint))steps.endpoint=device->Activate(kAudioClient,CLSCTX_ALL,nullptr,reinterpret_cast<void**>(&result));
        }
        if(device)device->Release();
        if(devices)devices->Release();
        return result;
    }

    IAudioClient* const client;
    IAudioRenderClient* const render;
    const UINT32 buffer;
    HRESULT result=S_OK;
};

// The output device for the mixer, and who wears it. A thread of its own opens
// a device while the mixer wants one (opening takes up to 45 ms, and longer
// when a device is on its way out: the mixer keeps the time meanwhile), and
// hears from Windows about the default device: a new one is tried at once, and
// headphones that went away while they were the default are what Android calls
// becoming noisy (ACTION_AUDIO_BECOMING_NOISY: the sound goes on in the room).
// That is said only when Windows itself says both: that the device was
// headphones or a headset (its form factor) and that it is no longer there.
// No name or identity of a device is logged.
class Devices final : public IMMNotificationClient {
public:
    // ANDRODOS_AUDIO_TEST, tests only: "lost", headphones that go away after half
    // a second of sound, two failed tries and then another device; "late", no
    // device until the second try.
    enum Test{kNone,kLost,kLate};
    Test test=kNone;

    Devices() {
        wchar_t value[8]{};const DWORD length=GetEnvironmentVariableW(L"ANDRODOS_AUDIO_TEST",value,8);
        if(length==4)test=std::wcscmp(value,L"lost")==0?kLost:std::wcscmp(value,L"late")==0?kLate:kNone;
    }
    std::unique_ptr<Endpoint> open(WasapiEndpoint::Steps& steps) {
        if(test==kNone)return WasapiEndpoint::open(steps);
        const int now=tries++;
        const bool there=test==kLost?now==0 || now>=3:now>=2;
        const int64_t life=test==kLost && now==0?kSecondNs/2:0;
        return there?std::make_unique<TestEndpoint>(kOutputRate,static_cast<size_t>(kOutputRate)*kOutputLatencyMs/1000,life,monotonicNanos):nullptr;
    }
    // After the mixer's own first try. had: it opened a device.
    void watch(bool had) {
        {std::lock_guard<std::mutex> l(lock);if(had)retry.lost(monotonicNanos());else retry.absent(monotonicNanos());}
        if(HANDLE thread=CreateThread(nullptr,0,[](void* self)->DWORD{static_cast<Devices*>(self)->run();return 0;},this,0,nullptr))CloseHandle(thread);
    }
    // The mixer plays without a device: one that was opened, or null for now. lost: one just went away.
    std::unique_ptr<Endpoint> take(bool lost) {
        std::lock_guard<std::mutex> l(lock);
        if(lost){retry.lost(monotonicNanos());went=true;}
        if(ready)return std::move(ready);
        if(!wanted || lost){wanted=true;wake.notify_all();}
        return nullptr;
    }
    // Nothing plays, or a device does.
    void enough() {std::lock_guard<std::mutex> l(lock);wanted=false;}

    // IMMNotificationClient, on Windows' threads: only notes what happened.
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if(!out)return E_POINTER;
        if(IsEqualGUID(id,kUnknown) || IsEqualGUID(id,kNotificationClient)){*out=this;return S_OK;}
        *out=nullptr;return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return 1;}   // never destroyed
    ULONG STDMETHODCALLTYPE Release() override {return 1;}
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR id,DWORD state) override {if(state!=DEVICE_STATE_ACTIVE)removed(id);return S_OK;}
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR id) override {removed(id);return S_OK;}
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow,ERole role,LPCWSTR) override {
        if(flow!=eRender || role!=eConsole)return S_OK;
        std::lock_guard<std::mutex> l(lock);changed=true;wake.notify_all();return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override {return S_OK;}
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR,const PROPERTYKEY) override {return S_OK;}

private:
    // A default device: whether it is worn, and since when it is not the default (0: it is).
    struct Known{std::wstring id;bool worn=false;int64_t until=0;};
    void removed(LPCWSTR id) {
        std::lock_guard<std::mutex> l(lock);
        // Windows may name the next default before it says that the last one is gone.
        const int64_t now=monotonicNanos();
        for(Known* known:{&current,&previous})
            if(id && known->worn && known->id==id && (!known->until || now-known->until<2*kSecondNs)){known->worn=false;noisy=true;wake.notify_all();}
    }
    // Windows' default device now.
    static Known look(IMMDeviceEnumerator* devices) {
        Known known;IMMDevice* device=nullptr;
        if(!devices || FAILED(devices->GetDefaultAudioEndpoint(eRender,eConsole,&device)) || !device)return known;
        LPWSTR id=nullptr;if(SUCCEEDED(device->GetId(&id)) && id){known.id=id;CoTaskMemFree(id);}
        IPropertyStore* store=nullptr;
        if(SUCCEEDED(device->OpenPropertyStore(STGM_READ,&store)) && store){
            PROPVARIANT value{};
            if(SUCCEEDED(store->GetValue(kFormFactor,&value)) && value.vt==VT_UI4)known.worn=value.ulVal==3 /*Headphones*/ || value.ulVal==5 /*Headset*/;
            PropVariantClear(&value);store->Release();
        }
        device->Release();
        return known;
    }
    static void tell() {
        JavaVM* vm=AndroDosAudioJavaVm();JNIEnv* env=nullptr;
        JavaVMAttachArgs args{JNI_VERSION_1_6,const_cast<char*>("AudioDevices"),nullptr};
        if(!vm || vm->AttachCurrentThreadAsDaemon(&env,&args)!=JNI_OK || !env)return;
        jclass service=env->FindClass("com/androdos/host/HostAudioService");
        jmethodID noisy=service?env->GetStaticMethodID(service,"becomingNoisy","()V"):nullptr;
        if(noisy)env->CallStaticVoidMethod(service,noisy);
        const bool failed=env->ExceptionCheck() || !noisy;
        if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}
        if(service)env->DeleteLocalRef(service);
        vm->DetachCurrentThread();
        std::fprintf(stderr,"ANDRODOS_AUDIO_DEVICE noisy=%s\n",failed?"failed":"told");std::fflush(stderr);
    }
    void run() {
        CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        IMMDeviceEnumerator* devices=nullptr;
        if(test==kNone && SUCCEEDED(CoCreateInstance(kDeviceEnumeratorClass,nullptr,CLSCTX_ALL,kDeviceEnumerator,reinterpret_cast<void**>(&devices))) && devices){
            const HRESULT heard=devices->RegisterEndpointNotificationCallback(this);
            Known first=look(devices);
            // Whether an app can be told at all in this AppContainer, without naming the device.
            std::fprintf(stderr,"ANDRODOS_AUDIO_DEVICE watch=0x%08lx default=%d worn=%d\n",static_cast<unsigned long>(heard),first.id.empty()?0:1,first.worn?1:0);std::fflush(stderr);
            std::lock_guard<std::mutex> l(lock);current=std::move(first);
        }
        int failed=0;
        std::unique_lock<std::mutex> l(lock);
        for(;;){
            const auto due=[&]{return changed || noisy || (went && test==kLost) || (wanted && !ready && !retry.left(monotonicNanos()));};
            if(wanted && !ready)wake.wait_for(l,std::chrono::nanoseconds(std::max<int64_t>(retry.left(monotonicNanos()),1000000)),due);
            else wake.wait(l,[&]{return changed || noisy || (went && test==kLost) || (wanted && !ready);});
            if(went && test==kLost)noisy=true;  // the test's device was headphones
            went=false;
            if(noisy){noisy=false;l.unlock();tell();l.lock();}
            if(changed){
                changed=false;l.unlock();Known next=look(devices);l.lock();
                if(next.id!=current.id){previous=std::move(current);previous.until=monotonicNanos();current=std::move(next);}
                if(!current.id.empty())retry.soon(monotonicNanos());
            }
            if(!wanted || ready || retry.left(monotonicNanos()))continue;
            l.unlock();WasapiEndpoint::Steps steps;auto opened=open(steps);l.lock();
            if(!opened){++failed;retry.failed(monotonicNanos());continue;}
            std::fprintf(stderr,"ANDRODOS_AUDIO_DEVICE opened buffer=%zu failed_tries=%d at_us=%lld\n",opened->bufferFrames(),failed,static_cast<long long>(monotonicNanos()/1000));std::fflush(stderr);
            failed=0;ready=std::move(opened);
        }
    }

    std::mutex lock;
    std::condition_variable wake;
    Retry retry;
    std::unique_ptr<Endpoint> ready;
    bool wanted=false,went=false,changed=false,noisy=false;
    Known current,previous;
    int tries=0;   // of the test's devices: the mixer's first one, then the thread's
};
Devices& devices(){static Devices* d=new Devices();return *d;}  // never destroyed, as the mixer

// ---------------------------------------------------------------- the server
struct Server {
    std::mutex lock;
    std::condition_variable wake;
    // Client state changes counted (under wakeLock, never held with a track's
    // lock taken after it): an idle mixer misses none of them.
    std::mutex wakeLock;
    uint64_t wakes=0;
    std::vector<std::shared_ptr<TrackShared>> tracks;
    bool running=false;
    int nextId=1;
};
Server& server(){static Server* s=new Server();return *s;}  // never destroyed: the mixer outlives static destructors

bool activeState(TrackShared::ServerState state) {
    return state==TrackShared::FILLING || state==TrackShared::ACTIVE || state==TrackShared::STOPPING;
}
// A track the mixer plays now: active, stopping, or filling with its start
// threshold reached (AudioFlinger's isReady()). Tracks that are only filling
// keep the output idle (AudioFlinger's mixer stays in standby without a ready
// track), so the output starts, empty, when the first one is ready.
bool playable(const TrackShared& t) {
    if(t.state==TrackShared::ACTIVE || t.state==TrackShared::STOPPING)return true;
    if(t.state!=TrackShared::FILLING)return false;
    return t.isStatic || t.written-t.consumed>=std::max<size_t>(1,std::min(t.startThreshold,t.bufferSize));
}

// Moves up to `want` source frames from the track into its float FIFO (under the track lock).
size_t fill(TrackShared& t,size_t want) {
    size_t moved=0;
    auto append=[&](const uint8_t* p,size_t frames){
        t.consumedHash.update(p,frames*t.frameSize);
        const size_t bytes=bytesPerSample(t.format);
        for(size_t i=0;i<frames;++i,p+=t.frameSize){
            const float l=sample(t.format,p);
            const float r=t.channels>1?sample(t.format,p+bytes):l;
            t.fifo.push_back(l);t.fifo.push_back(r);
        }
        t.consumed+=frames;moved+=frames;
    };
    if(!t.isStatic){
        while(moved<want && t.written>t.consumed){
            const size_t at=static_cast<size_t>(t.consumed%t.frameCount);
            const size_t take=static_cast<size_t>(std::min<uint64_t>({want-moved,t.written-t.consumed,t.frameCount-at}));
            append(t.data+at*t.frameSize,take);
        }
        return moved;
    }
    while(moved<want && !t.bufferEnd){
        const size_t end=t.loopCount!=0 ? t.loopEnd : t.frameCount;
        if(t.staticPosition>=end){
            if(t.loopCount!=0){t.staticPosition=t.loopStart;if(t.loopCount>0)--t.loopCount;continue;}
            t.bufferEnd=true;break;
        }
        const size_t take=std::min(want-moved,end-t.staticPosition);
        append(t.data+t.staticPosition*t.frameSize,take);t.staticPosition+=take;
    }
    return moved;
}

// Adds up to n output frames of the track to mix; marks the frames it carried.
void pull(TrackShared& t,float* mix,uint8_t* carried,size_t n) {
    if(t.state==TrackShared::FILLING){
        const uint64_t ready=t.isStatic ? t.frameCount : t.written-t.consumed;
        if(!t.isStatic && ready<std::max<size_t>(1,std::min(t.startThreshold,t.bufferSize)))return;
        t.state=TrackShared::ACTIVE;
    }
    // 32.32 phase step: exactly 1.0 when the track runs at the output rate.
    const uint64_t step=(static_cast<uint64_t>(t.sampleRate)<<32)/kOutputRate;
    const float left=t.volume[0],right=t.volume[1];
    size_t produced=0;
    for(;produced<n;++produced){
        const size_t index=static_cast<size_t>(t.phase>>32);
        const uint32_t frac=static_cast<uint32_t>(t.phase);
        const size_t needed=index+(frac?2:1);
        if(t.fifo.size()/2<needed){
            const size_t estimate=static_cast<size_t>(((n-produced)*step)>>32)+2;
            fill(t,needed-t.fifo.size()/2+estimate);
            if(t.fifo.size()/2<needed)break;
        }
        float l=t.fifo[2*index],r=t.fifo[2*index+1];
        if(frac){
            const float f=static_cast<float>(frac/4294967296.0);
            l+=(t.fifo[2*index+2]-l)*f;r+=(t.fifo[2*index+3]-r)*f;
        }
        mix[2*produced]+=l*left;mix[2*produced+1]+=r*right;carried[produced]=1;
        t.phase+=step;
    }
    const size_t done=std::min(static_cast<size_t>(t.phase>>32),t.fifo.size()/2);
    if(done){t.fifo.erase(t.fifo.begin(),t.fifo.begin()+2*done);t.phase-=static_cast<uint64_t>(done)<<32;}
    const bool empty=t.fifo.size()/2<=static_cast<size_t>(t.phase>>32) && (t.isStatic ? t.bufferEnd : t.written==t.consumed);
    if(produced<n){
        if(t.state==TrackShared::STOPPING && empty){t.state=TrackShared::STOPPED;t.fifo.clear();t.phase=0;}
        else if(t.state==TrackShared::ACTIVE && !t.inUnderrun){t.inUnderrun=true;++t.underruns;}
    }else t.inUnderrun=false;
    t.timestampPosition=t.consumed;t.timestampNanos=monotonicNanos();
}

const char* sinkName(const Output& r){return !r.device()?"capture":devices().test?"test":"wasapi";}

DWORD WINAPI mixerMain(void*) {
    const int64_t opening=monotonicNanos();
    const HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    WasapiEndpoint::Steps steps;
    Output renderer(kOutputRate,kOutputPeriodFrames,monotonicNanos);renderer.attach(devices().open(steps));
    std::fprintf(stderr,"ANDRODOS_AUDIO_OUTPUT sink=%s rate=%u channels=%u period=%zu buffer=%zu com=0x%08lx activate=0x%08lx enumerator=0x%08lx endpoint=0x%08lx initialize=0x%08lx service=0x%08lx open_us=%lld at_us=%lld\n",
        sinkName(renderer),kOutputRate,kOutputChannels,kOutputPeriodFrames,renderer.bufferFrames(),static_cast<unsigned long>(com),
        static_cast<unsigned long>(steps.activate),static_cast<unsigned long>(steps.enumerator),static_cast<unsigned long>(steps.endpoint),
        static_cast<unsigned long>(steps.initialize),static_cast<unsigned long>(steps.service),
        static_cast<long long>((monotonicNanos()-opening)/1000),static_cast<long long>(monotonicNanos()/1000));
    std::fflush(stderr);
    devices().watch(renderer.device());
    unsigned lost=renderer.lost();
    // One "burst" runs from the first active track to the moment none is
    // active: what the renderer received in it is reported then.
    Sha256 burstHash;uint64_t burstFrames=0,burstCarried=0;bool burst=false;
    std::vector<float> mix;std::vector<uint8_t> carried;std::vector<int16_t> out;
    androdos::media::TimerResolution ticks;   // 1 ms while sound plays
    ticks.set(true);ticks.set(false);          // loads winmm.dll now, not with the first sound
    auto& s=server();
    for(;;){
        std::vector<std::shared_ptr<TrackShared>> tracks;
        uint64_t seen;
        {std::lock_guard<std::mutex> w(s.wakeLock);seen=s.wakes;}
        {
            std::unique_lock<std::mutex> l(s.lock);
            tracks=s.tracks;
        }
        bool active=false;
        for(auto& t:tracks){std::lock_guard<std::mutex> g(t->lock);if(!t->released && playable(*t))active=true;}
        if(!active){
            if(burst){
                std::fprintf(stderr,"ANDRODOS_AUDIO_RENDER sink=%s frames=%llu track_frames=%llu track_sha256=%s\n",sinkName(renderer),
                    static_cast<unsigned long long>(burstFrames),static_cast<unsigned long long>(burstCarried),burstHash.hex().c_str());
                std::fflush(stderr);burst=false;burstFrames=burstCarried=0;
            }
            renderer.stop();ticks.set(false);devices().enough();
            std::unique_lock<std::mutex> w(s.wakeLock);
            s.wake.wait_for(w,std::chrono::milliseconds(100),[&]{return s.wakes!=seen;});
            continue;
        }
        burst=true;ticks.set(true);renderer.start();
        if(!renderer.device()){
            // The capture sink's clock runs until there is a device again.
            const bool went=renderer.lost()!=lost;
            if(went){std::fprintf(stderr,"ANDRODOS_AUDIO_DEVICE lost at_us=%lld\n",static_cast<long long>(monotonicNanos()/1000));std::fflush(stderr);}
            if(auto device=devices().take(went)){renderer.attach(std::move(device));devices().enough();}
            lost=renderer.lost();
        }
        size_t frames=renderer.writable();
        if(frames<kOutputPeriodFrames){Sleep(2);continue;}
        frames-=frames%kOutputPeriodFrames;
        mix.assign(frames*2,0.0f);carried.assign(frames,0);
        for(auto& t:tracks){
            {
                std::lock_guard<std::mutex> g(t->lock);
                // A released track's static buffer may already be gone.
                if(!t->released && activeState(t->state))pull(*t,mix.data(),carried.data(),frames);
            }
            t->space.notify_all();
        }
        out.resize(frames*2);
        for(size_t i=0;i<frames*2;++i){
            const float v=std::clamp(mix[i]*32768.0f,-32768.0f,32767.0f);
            out[i]=static_cast<int16_t>(std::lrintf(v));
        }
        renderer.write(out.data(),frames);
        burstFrames+=frames;
        for(size_t i=0;i<frames;++i)if(carried[i]){burstHash.update(&out[2*i],2*sizeof(int16_t));++burstCarried;}
    }
}
// The mixer thread, once (with the server's lock held).
void startMixer(Server& s) {
    if(s.running)return;
    HANDLE thread=CreateThread(nullptr,0,mixerMain,nullptr,0,nullptr);
    if(thread){SetThreadPriority(thread,THREAD_PRIORITY_TIME_CRITICAL);CloseHandle(thread);s.running=true;}
}
}  // namespace

void openOutput() {
    auto& s=server();
    std::lock_guard<std::mutex> l(s.lock);
    startMixer(s);
}

std::shared_ptr<TrackShared> createTrack(audio_stream_type_t stream,audio_format_t format,uint32_t channels,
                                         uint32_t sampleRate,size_t frameCount,void* staticData) {
    auto t=std::make_shared<TrackShared>();
    t->stream=stream;t->format=format;t->channels=channels;t->sampleRate=sampleRate;
    t->frameSize=bytesPerSample(format)*channels;t->frameCount=frameCount;t->bufferSize=frameCount;t->startThreshold=frameCount;
    t->isStatic=staticData!=nullptr;
    if(t->isStatic)t->data=static_cast<uint8_t*>(staticData);
    else{t->ring.assign(frameCount*t->frameSize,0);t->data=t->ring.data();}
    auto& s=server();
    std::lock_guard<std::mutex> l(s.lock);
    t->id=s.nextId++;
    s.tracks.push_back(t);
    startMixer(s);
    return t;
}

void releaseTrack(const std::shared_ptr<TrackShared>& track) {
    if(!track)return;
    auto& s=server();
    {
        std::lock_guard<std::mutex> l(s.lock);
        s.tracks.erase(std::remove(s.tracks.begin(),s.tracks.end(),track),s.tracks.end());
    }
    std::lock_guard<std::mutex> g(track->lock);
    track->released=true;++track->interrupts;
    std::fprintf(stderr,"ANDRODOS_AUDIO_TRACK id=%d rate=%u channels=%u format=%#x mode=%s frames=%llu sha256=%s underruns=%u\n",
        track->id,track->sampleRate,track->channels,static_cast<unsigned>(track->format),track->isStatic?"static":"stream",
        static_cast<unsigned long long>(track->consumed),track->consumedHash.hex().c_str(),track->underruns);
    std::fflush(stderr);
    track->space.notify_all();
    wakeMixer();
}

void wakeMixer(){
    auto& s=server();
    {std::lock_guard<std::mutex> w(s.wakeLock);++s.wakes;}
    s.wake.notify_all();
}

bool streamActive(audio_stream_type_t stream) {
    auto& s=server();
    std::lock_guard<std::mutex> l(s.lock);
    for(auto& t:s.tracks){
        std::lock_guard<std::mutex> g(t->lock);
        if(t->stream==stream && (t->state==TrackShared::ACTIVE || t->state==TrackShared::STOPPING))return true;
    }
    return false;
}

}  // namespace androdos::audio
