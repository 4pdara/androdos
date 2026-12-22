// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// See video_encoder.h: Windows' H.264 encoders as Media Foundation transforms.
//
// Media Foundation is loaded when an app first asks, as the engine's camera
// does (engine/src/camera.cpp): Windows N has none. A graphics card's
// encoder is an asynchronous transform that tells by events when it wants a
// picture and when it has one; before its first use for a size it encodes a
// few pictures as a trial, because a driver may list an encoder that does
// not work in an app's process. Windows' own is a synchronous one.
// The Media Foundation headers name types of the parts the media build leaves out.
#undef NOGDI
#undef NOUSER
#undef WIN32_LEAN_AND_MEAN
#ifndef INITGUID
#define INITGUID
#endif
#include <windows.h>
#include <strmif.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <codecapi.h>
#include "video_encoder.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>
#include <utility>

namespace android {
namespace {

const GUID kRateControl = {STATIC_CODECAPI_AVEncCommonRateControlMode};
const GUID kMeanBitRate = {STATIC_CODECAPI_AVEncCommonMeanBitRate};
const GUID kGopSize = {STATIC_CODECAPI_AVEncMPVGOPSize};
const GUID kReordered = {STATIC_CODECAPI_AVEncMPVDefaultBPictureCount};
const GUID kLowLatency = {STATIC_CODECAPI_AVLowLatencyMode};
const GUID kForceKey = {STATIC_CODECAPI_AVEncVideoForceKeyFrame};
const GUID kCodecApi = {0x901db4c7, 0x31ce, 0x41a2, {0x85, 0xdc, 0x8f, 0xa0, 0xbf, 0x41, 0xb8, 0xda}};  // IID_ICodecAPI
// The software encoder's own class: Windows Server may have it without listing it.
const GUID kMicrosoftEncoder = {0x6ca50344, 0x051a, 0x4ded, {0x97, 0x79, 0xa4, 0x33, 0x05, 0x16, 0x5e, 0x35}};

constexpr int kEventMs = 3000;   // a transform that says nothing for so long has failed
constexpr int kLastMs = 10000;   // for all of its last pictures

template <typename T>
class Com {
public:
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() { reset(); }
    void reset() { if (mObject) mObject->Release(); mObject = nullptr; }
    T* get() const { return mObject; }
    T* operator->() const { return mObject; }
    T** out() { reset(); return &mObject; }
    explicit operator bool() const { return mObject != nullptr; }

private:
    T* mObject = nullptr;
};

struct MediaFoundation {
    decltype(&::MFStartup) startup = nullptr;
    decltype(&::MFShutdown) shutdown = nullptr;
    decltype(&::MFTEnumEx) transforms = nullptr;
    decltype(&::MFCreateMediaType) type = nullptr;
    decltype(&::MFCreateSample) sample = nullptr;
    decltype(&::MFCreateMemoryBuffer) memory = nullptr;
    bool ready = false;
};
const MediaFoundation& mf() {
    static const MediaFoundation loaded = [] {
        MediaFoundation m;
        const HMODULE platform = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!platform) return m;
        const auto find = [platform](const char* name, auto& function) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(reinterpret_cast<void*>(GetProcAddress(platform, name)));
            return function != nullptr;
        };
        m.ready = find("MFStartup", m.startup) && find("MFShutdown", m.shutdown) && find("MFTEnumEx", m.transforms) &&
                  find("MFCreateMediaType", m.type) && find("MFCreateSample", m.sample) && find("MFCreateMemoryBuffer", m.memory);
        return m;
    }();
    return loaded;
}

// COM and Media Foundation for one thread's use.
class Session {
public:
    Session() : mCom(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {
        if (mf().ready) mStarted = mf().startup(MF_VERSION, MFSTARTUP_LITE);
    }
    ~Session() {
        if (SUCCEEDED(mStarted)) mf().shutdown();
        if (SUCCEEDED(mCom)) CoUninitialize();
    }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    bool ready() const { return SUCCEEDED(mStarted); }

private:
    HRESULT mCom, mStarted = E_NOTIMPL;
};

// The transforms Windows lists for NV12 to H.264, best first.
struct Listed {
    IMFActivate** list = nullptr;
    UINT32 count = 0;
    explicit Listed(UINT32 flags) {
        const MFT_REGISTER_TYPE_INFO in{MFMediaType_Video, MFVideoFormat_NV12}, out{MFMediaType_Video, MFVideoFormat_H264};
        if (FAILED(mf().transforms(MFT_CATEGORY_VIDEO_ENCODER, flags | MFT_ENUM_FLAG_SORTANDFILTER, &in, &out, &list, &count))) {
            list = nullptr;
            count = 0;
        }
    }
    ~Listed() {
        for (UINT32 i = 0; i < count; ++i) list[i]->Release();
        CoTaskMemFree(list);
    }
    Listed(const Listed&) = delete;
    Listed& operator=(const Listed&) = delete;
};
constexpr UINT32 kSoftware = MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_ASYNCMFT;

std::string name_of(IMFActivate* activate) {
    WCHAR* text = nullptr;
    UINT32 length = 0;
    std::string name;
    if (SUCCEEDED(activate->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute, &text, &length))) {
        for (UINT32 i = 0; i < length && i < 60; ++i) name += text[i] > 32 && text[i] < 127 ? static_cast<char>(text[i]) : '-';
        CoTaskMemFree(text);
    }
    return name.empty() ? "unnamed" : name;
}

class Transform final : public VideoEncoder {
public:
    Transform(const VideoEncoderConfig& config, std::string name, bool hardware)
        : mConfig(config), mName(std::move(name)), mHardware(hardware), mDuration(static_cast<LONGLONG>(std::llround(1e7 / config.fps))) {}
    ~Transform() override {
        if (mStreaming) mTransform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        mCodec.reset();
        mEvents.reset();
        if (mTransform) {
            Com<IMFShutdown> shut;
            if (SUCCEEDED(mTransform->QueryInterface(IID_IMFShutdown, reinterpret_cast<void**>(shut.out())))) shut->Shutdown();
        }
        mTransform.reset();
        if (mActivate) mActivate->ShutdownObject();
        mActivate.reset();
    }

    // What failed, or null.
    const char* open(IMFActivate* activate) {
        if (activate) {
            activate->AddRef();
            *mActivate.out() = activate;
            mResult = activate->ActivateObject(IID_IMFTransform, reinterpret_cast<void**>(mTransform.out()));
        } else {
            mResult = CoCreateInstance(kMicrosoftEncoder, nullptr, CLSCTX_INPROC_SERVER, IID_IMFTransform, reinterpret_cast<void**>(mTransform.out()));
        }
        if (FAILED(mResult) || !mTransform) return "activation";
        Com<IMFAttributes> attributes;
        UINT32 asynchronous = 0;
        if (SUCCEEDED(mTransform->GetAttributes(attributes.out())) && attributes) attributes->GetUINT32(MF_TRANSFORM_ASYNC, &asynchronous);
        if (asynchronous) {
            mResult = attributes->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
            if (SUCCEEDED(mResult)) mResult = mTransform->QueryInterface(IID_IMFMediaEventGenerator, reinterpret_cast<void**>(mEvents.out()));
            if (FAILED(mResult)) return "events";
        }
        // A transform with fixed streams answers E_NOTIMPL: they are 0 and 0.
        if (FAILED(mTransform->GetStreamIDs(1, &mIn, 1, &mOut))) mIn = mOut = 0;
        if (FAILED(mTransform->QueryInterface(kCodecApi, reinterpret_cast<void**>(mCodec.out())))) mCodec.reset();
        const UINT32 rate = mConfig.constantBitrate ? eAVEncCommonRateControlMode_CBR : eAVEncCommonRateControlMode_UnconstrainedVBR;
        set(kRateControl, rate);
        set(kMeanBitRate, static_cast<UINT32>(mConfig.bitrate));
        const double gop = mConfig.keySeconds * mConfig.fps;
        set(kGopSize, mConfig.keySeconds < 0 ? 1000000u : static_cast<UINT32>(std::clamp(gop, 1.0, 1000000.0)));
        const bool ordered = set(kReordered, 0);
        turn_on(kLowLatency);
        // Without that promise a profile that has no reordered pictures.
        int profile = mConfig.profile ? mConfig.profile : 77;
        if (!ordered) profile = 66;
        mResult = output_type(profile);
        if (FAILED(mResult) && profile != 66 && !mConfig.profile) mResult = output_type(66);
        if (FAILED(mResult)) return "output-type";
        mResult = input_type();
        if (FAILED(mResult)) return "input-type";
        MFT_OUTPUT_STREAM_INFO info{};
        mResult = mTransform->GetOutputStreamInfo(mOut, &info);
        if (FAILED(mResult)) return "output-stream";
        layout(info);
        header();
        mResult = mTransform->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        if (SUCCEEDED(mResult)) mResult = mTransform->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        if (FAILED(mResult)) return "start";
        mStreaming = true;
        return nullptr;
    }

    bool encode(const uint8_t* nv12, int64_t ptsUs, bool key, std::vector<EncodedPicture>* out) override {
        if (mFailed) return false;
        if (mEvents) {
            for (int waited = 0; mWanted == 0; ++waited) {
                if (!events(out)) return false;
                if (mWanted) break;
                if (waited >= kEventMs) return failed("wants-no-picture", E_PENDING);
                Sleep(1);
            }
        }
        if (key) set(kForceKey, 1);
        const DWORD size = static_cast<DWORD>(static_cast<size_t>(mConfig.width) * mConfig.height * 3 / 2);
        Com<IMFSample> sample;
        Com<IMFMediaBuffer> buffer;
        BYTE* to = nullptr;
        HRESULT hr = mf().sample(sample.out());
        if (SUCCEEDED(hr)) hr = mf().memory(size, buffer.out());
        if (SUCCEEDED(hr)) hr = buffer->Lock(&to, nullptr, nullptr);
        if (SUCCEEDED(hr)) {
            std::memcpy(to, nv12, size);
            buffer->Unlock();
            hr = buffer->SetCurrentLength(size);
        }
        if (SUCCEEDED(hr)) hr = sample->AddBuffer(buffer.get());
        if (SUCCEEDED(hr)) hr = sample->SetSampleTime(ptsUs * 10);
        if (SUCCEEDED(hr)) hr = sample->SetSampleDuration(mDuration);
        if (FAILED(hr)) return failed("sample", hr);
        hr = mTransform->ProcessInput(mIn, sample.get(), 0);
        if (hr == MF_E_NOTACCEPTING && !mEvents) {  // full: what it finished first
            if (!outputs(out)) return false;
            hr = mTransform->ProcessInput(mIn, sample.get(), 0);
        }
        if (FAILED(hr)) return failed("input", hr);
        if (mEvents) --mWanted;
        ++mPending;
        return mEvents ? events(out) : outputs(out);
    }

    bool poll(int milliseconds, std::vector<EncodedPicture>* out) override {
        if (mFailed) return false;
        if (!mEvents) return true;  // it gave all it had with the last picture
        const size_t before = out->size();
        for (int waited = 0;; ++waited) {
            if (!events(out)) return false;
            if (out->size() != before || waited >= milliseconds) return true;
            Sleep(1);
        }
    }

    bool finish(std::vector<EncodedPicture>* out) override {
        if (mFailed) return false;
        mTransform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        const HRESULT hr = mTransform->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
        if (FAILED(hr)) return failed("drain", hr);
        if (!mEvents) return outputs(out);
        mDrained = false;
        for (int waited = 0; !mDrained; ++waited) {
            if (!events(out)) return false;
            if (mDrained) break;
            if (waited >= kLastMs) return failed("drain-time", E_PENDING);
            Sleep(1);
        }
        return true;
    }

    int pending() const override { return mPending; }
    bool setBitrate(int bitrate) override { return set(kMeanBitRate, static_cast<UINT32>(bitrate)); }
    const std::vector<uint8_t>& sps() const override { return mSps; }
    const std::vector<uint8_t>& pps() const override { return mPps; }
    const std::string& name() const override { return mName; }
    bool hardware() const override { return mHardware; }
    HRESULT result() const { return mResult; }

private:
    bool failed(const char* where, HRESULT hr) {
        mFailed = true;
        mResult = hr;
        std::fprintf(stderr, "ANDRODOS_VIDEO_ENCODER failed=%s error=0x%08lx encoder=%s\n", where, static_cast<unsigned long>(hr), mName.c_str());
        std::fflush(stderr);
        return false;
    }
    bool set(const GUID& what, UINT32 value) {
        VARIANT v{};
        v.vt = VT_UI4;
        v.ulVal = value;
        return mCodec && SUCCEEDED(mCodec->SetValue(&what, &v));
    }
    bool turn_on(const GUID& what) {
        VARIANT v{};
        v.vt = VT_BOOL;
        v.boolVal = VARIANT_TRUE;
        return mCodec && SUCCEEDED(mCodec->SetValue(&what, &v));
    }
    static UINT64 pair(UINT32 high, UINT32 low) { return (static_cast<UINT64>(high) << 32) | low; }
    HRESULT describe(IMFMediaType* type, const GUID& subtype) {
        HRESULT hr = type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        if (SUCCEEDED(hr)) hr = type->SetGUID(MF_MT_SUBTYPE, subtype);
        if (SUCCEEDED(hr)) hr = type->SetUINT64(MF_MT_FRAME_SIZE, pair(static_cast<UINT32>(mConfig.width), static_cast<UINT32>(mConfig.height)));
        if (SUCCEEDED(hr)) hr = type->SetUINT64(MF_MT_FRAME_RATE, pair(static_cast<UINT32>(std::lround(mConfig.fps * 1000)), 1000));
        if (SUCCEEDED(hr)) hr = type->SetUINT64(MF_MT_PIXEL_ASPECT_RATIO, pair(1, 1));
        if (SUCCEEDED(hr)) hr = type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        if (SUCCEEDED(hr)) hr = type->SetUINT32(MF_MT_YUV_MATRIX, mConfig.bt709 ? MFVideoTransferMatrix_BT709 : MFVideoTransferMatrix_BT601);
        if (SUCCEEDED(hr)) hr = type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
        return hr;
    }
    HRESULT output_type(int profile) {
        Com<IMFMediaType> type;
        HRESULT hr = mf().type(type.out());
        if (SUCCEEDED(hr)) hr = describe(type.get(), MFVideoFormat_H264);
        if (SUCCEEDED(hr)) hr = type->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(mConfig.bitrate));
        if (SUCCEEDED(hr)) hr = type->SetUINT32(MF_MT_MPEG2_PROFILE, static_cast<UINT32>(profile));
        return SUCCEEDED(hr) ? mTransform->SetOutputType(mOut, type.get(), 0) : hr;
    }
    HRESULT input_type() {
        Com<IMFMediaType> type;
        HRESULT hr = mf().type(type.out());
        if (SUCCEEDED(hr)) hr = describe(type.get(), MFVideoFormat_NV12);
        if (SUCCEEDED(hr)) hr = type->SetUINT32(MF_MT_DEFAULT_STRIDE, static_cast<UINT32>(mConfig.width));
        return SUCCEEDED(hr) ? mTransform->SetInputType(mIn, type.get(), 0) : hr;
    }
    void layout(const MFT_OUTPUT_STREAM_INFO& info) {
        mOwnSamples = (info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) != 0;
        mOutBytes = std::max<DWORD>(info.cbSize, static_cast<DWORD>(static_cast<size_t>(mConfig.width) * mConfig.height * 3 / 2 + 65536));
    }
    // The parameter sets of the type, when it already has them.
    void header() {
        Com<IMFMediaType> type;
        UINT8* bytes = nullptr;
        UINT32 size = 0;
        if (FAILED(mTransform->GetOutputCurrentType(mOut, type.out())) || !type) return;
        if (FAILED(type->GetAllocatedBlob(MF_MT_MPEG_SEQUENCE_HEADER, &bytes, &size))) return;
        EncodedPicture none;
        split(bytes, size, &none);
        CoTaskMemFree(bytes);
    }
    // Annex B units: the parameter sets are kept apart, delimiters go.
    void split(const uint8_t* data, size_t size, EncodedPicture* picture) {
        const auto next = [&](size_t at) {  // the next 00 00 01
            for (; at + 3 <= size; ++at)
                if (data[at] == 0 && data[at + 1] == 0 && data[at + 2] == 1) return at;
            return size;
        };
        for (size_t start = next(0); start < size;) {
            const size_t begin = start + 3, following = next(begin);
            size_t end = following;
            while (end > begin && data[end - 1] == 0) --end;  // the next start code's own zero, and padding
            start = following;
            if (end <= begin) continue;
            const int kind = data[begin] & 0x1F;
            std::vector<uint8_t>* to = kind == 7 ? &mSps : kind == 8 ? &mPps : &picture->bytes;
            if (kind == 9 || kind == 12) continue;
            if (kind == 7 || kind == 8) to->clear();
            if (kind == 5) picture->key = true;
            static constexpr uint8_t kStart[4] = {0, 0, 0, 1};
            to->insert(to->end(), kStart, kStart + 4);
            to->insert(to->end(), data + begin, data + end);
        }
    }
    // One picture: S_OK, MF_E_TRANSFORM_NEED_MORE_INPUT, or an error.
    HRESULT output(std::vector<EncodedPicture>* out) {
        for (int changes = 0; changes < 4; ++changes) {
            Com<IMFSample> own;
            Com<IMFMediaBuffer> buffer;
            HRESULT hr = S_OK;
            if (!mOwnSamples) {
                hr = mf().sample(own.out());
                if (SUCCEEDED(hr)) hr = mf().memory(mOutBytes, buffer.out());
                if (SUCCEEDED(hr)) hr = own->AddBuffer(buffer.get());
                if (FAILED(hr)) return hr;
            }
            MFT_OUTPUT_DATA_BUFFER data{};
            data.dwStreamID = mOut;
            data.pSample = own.get();
            DWORD status = 0;
            hr = mTransform->ProcessOutput(0, 1, &data, &status);
            if (data.pEvents) data.pEvents->Release();
            Com<IMFSample> given;
            if (data.pSample && data.pSample != own.get()) *given.out() = data.pSample;
            if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
                Com<IMFMediaType> type;
                MFT_OUTPUT_STREAM_INFO info{};
                hr = mTransform->GetOutputAvailableType(mOut, 0, type.out());
                if (SUCCEEDED(hr)) hr = mTransform->SetOutputType(mOut, type.get(), 0);
                if (SUCCEEDED(hr)) hr = mTransform->GetOutputStreamInfo(mOut, &info);
                if (FAILED(hr)) return hr;
                layout(info);
                header();
                if (mEvents) return S_OK;  // it says anew when it has the picture
                continue;
            }
            if (FAILED(hr)) return hr;
            IMFSample* sample = given ? given.get() : own.get();
            if (!sample) return E_UNEXPECTED;
            Com<IMFMediaBuffer> whole;
            BYTE* bytes = nullptr;
            DWORD length = 0;
            LONGLONG time = 0;
            hr = sample->ConvertToContiguousBuffer(whole.out());
            if (SUCCEEDED(hr)) hr = sample->GetSampleTime(&time);
            if (SUCCEEDED(hr)) hr = whole->Lock(&bytes, nullptr, &length);
            if (FAILED(hr)) return hr;
            EncodedPicture picture;
            split(bytes, length, &picture);
            whole->Unlock();
            // The nearest microsecond: some encoders round the time in their own units.
            picture.ptsUs = (time + 5) / 10;
            if (mSps.empty() || mPps.empty()) header();
            if (mPending > 0) --mPending;
            if (!picture.bytes.empty()) out->push_back(std::move(picture));
            return S_OK;
        }
        return MF_E_TRANSFORM_STREAM_CHANGE;
    }
    bool outputs(std::vector<EncodedPicture>* out) {
        for (;;) {
            const HRESULT hr = output(out);
            if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) return true;
            if (FAILED(hr)) return failed("output", hr);
        }
    }
    // The events there are now.
    bool events(std::vector<EncodedPicture>* out) {
        for (;;) {
            Com<IMFMediaEvent> event;
            HRESULT hr = mEvents->GetEvent(MF_EVENT_FLAG_NO_WAIT, event.out());
            if (hr == MF_E_NO_EVENTS_AVAILABLE) return true;
            MediaEventType type = MEUnknown;
            HRESULT status = S_OK;
            if (SUCCEEDED(hr)) hr = event->GetType(&type);
            if (SUCCEEDED(hr)) event->GetStatus(&status);
            if (SUCCEEDED(hr)) hr = status;
            if (FAILED(hr)) return failed("event", hr);
            if (type == METransformNeedInput) {
                ++mWanted;
            } else if (type == METransformHaveOutput) {
                hr = output(out);
                if (FAILED(hr) && hr != MF_E_TRANSFORM_NEED_MORE_INPUT) return failed("output", hr);
            } else if (type == METransformDrainComplete) {
                mDrained = true;
            }
        }
    }

    const VideoEncoderConfig mConfig;
    const std::string mName;
    const bool mHardware;
    const LONGLONG mDuration;
    Com<IMFActivate> mActivate;
    Com<IMFTransform> mTransform;
    Com<IMFMediaEventGenerator> mEvents;  // an asynchronous transform's
    Com<ICodecAPI> mCodec;
    DWORD mIn = 0, mOut = 0, mOutBytes = 0;
    bool mOwnSamples = false, mStreaming = false, mDrained = false, mFailed = false;
    int mWanted = 0, mPending = 0;
    HRESULT mResult = S_OK;
    std::vector<uint8_t> mSps, mPps;
};

// An encoder with the session it needs, on its owner's thread.
class Owned final : public VideoEncoder {
public:
    Owned(std::unique_ptr<Session> session, std::unique_ptr<Transform> transform) : mSession(std::move(session)), mTransform(std::move(transform)) {}
    ~Owned() override { mTransform.reset(); }
    bool encode(const uint8_t* nv12, int64_t ptsUs, bool key, std::vector<EncodedPicture>* out) override { return mTransform->encode(nv12, ptsUs, key, out); }
    bool poll(int milliseconds, std::vector<EncodedPicture>* out) override { return mTransform->poll(milliseconds, out); }
    bool finish(std::vector<EncodedPicture>* out) override { return mTransform->finish(out); }
    int pending() const override { return mTransform->pending(); }
    bool setBitrate(int bitrate) override { return mTransform->setBitrate(bitrate); }
    const std::vector<uint8_t>& sps() const override { return mTransform->sps(); }
    const std::vector<uint8_t>& pps() const override { return mTransform->pps(); }
    const std::string& name() const override { return mTransform->name(); }
    bool hardware() const override { return mTransform->hardware(); }

private:
    std::unique_ptr<Session> mSession;
    std::unique_ptr<Transform> mTransform;
};

// The trial of a graphics card's encoder: grey pictures, all of which must
// come back with parameter sets and a key picture first.
bool works(const VideoEncoderConfig& config, IMFActivate* activate, const std::string& name) {
    static std::mutex& lock = *new std::mutex;
    static auto& verdicts = *new std::map<std::pair<std::string, std::pair<int, int>>, bool>;
    const auto what = std::make_pair(name, std::make_pair(config.width, config.height));
    std::lock_guard<std::mutex> hold(lock);
    const auto known = verdicts.find(what);
    if (known != verdicts.end()) return known->second;
    constexpr int kPictures = 4;
    Transform transform(config, name, true);
    const char* failed = transform.open(activate);
    std::vector<EncodedPicture> out;
    if (!failed) {
        std::vector<uint8_t> grey(static_cast<size_t>(config.width) * config.height * 3 / 2, 128);
        bool good = true;
        for (int i = 0; good && i < kPictures; ++i) good = transform.encode(grey.data(), std::llround(i * 1e6 / config.fps), i == 0, &out);
        if (!good || !transform.finish(&out)) failed = "pictures";
        else if (out.size() != kPictures || !out[0].key || transform.sps().empty() || transform.pps().empty()) failed = "result";
        for (size_t i = 1; !failed && i < out.size(); ++i)
            if (out[i].ptsUs <= out[i - 1].ptsUs) failed = "order";
    }
    std::fprintf(stderr, "ANDRODOS_VIDEO_ENCODER trial=%s encoder=%s size=%dx%d pictures=%zu error=0x%08lx\n", failed ? failed : "ok", name.c_str(),
                 config.width, config.height, out.size(), static_cast<unsigned long>(transform.result()));
    std::fflush(stderr);
    return verdicts[what] = failed == nullptr;
}

}  // namespace

bool VideoEncoder::Available() {
    static const bool available = [] {
        bool found = false;
        // On a thread of its own: the caller's COM is the app's.
        std::thread([&found] {
            const Session session;
            if (!session.ready()) return;
            const Listed software(kSoftware), hardware(MFT_ENUM_FLAG_HARDWARE);
            Com<IUnknown> own;
            found = software.count || hardware.count;
            if (!found) found = SUCCEEDED(CoCreateInstance(kMicrosoftEncoder, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUnknown), reinterpret_cast<void**>(own.out())));
            std::fprintf(stderr, "ANDRODOS_VIDEO_ENCODER listed software=%u hardware=%u available=%d\n", software.count, hardware.count, found ? 1 : 0);
        }).join();
        if (!mf().ready) std::fprintf(stderr, "ANDRODOS_VIDEO_ENCODER listed media-foundation=0 available=0\n");
        std::fflush(stderr);
        return found;
    }();
    return available;
}

std::unique_ptr<VideoEncoder> VideoEncoder::Create(const VideoEncoderConfig& config, std::string* why) {
    auto session = std::make_unique<Session>();
    if (!session->ready()) {
        *why = "Windows has no Media Foundation";
        return nullptr;
    }
    std::string reasons;
    const auto open = [&](IMFActivate* activate, const std::string& name, bool hardware) -> std::unique_ptr<VideoEncoder> {
        auto transform = std::make_unique<Transform>(config, name, hardware);
        if (const char* failed = transform->open(activate)) {
            char text[160];
            std::snprintf(text, sizeof(text), "%s%s: %s 0x%08lx", reasons.empty() ? "" : "; ", name.c_str(), failed, static_cast<unsigned long>(transform->result()));
            reasons += text;
            return nullptr;
        }
        return std::unique_ptr<VideoEncoder>(new Owned(std::move(session), std::move(transform)));
    };
    std::unique_ptr<VideoEncoder> encoder;
    {
        // The trial shuts the object it used: the encoder itself comes from a list of its own.
        const Listed tried(MFT_ENUM_FLAG_HARDWARE), hardware(MFT_ENUM_FLAG_HARDWARE);
        for (UINT32 i = 0; !encoder && i < std::min(tried.count, hardware.count); ++i) {
            const std::string name = name_of(hardware.list[i]);
            if (name == name_of(tried.list[i]) && works(config, tried.list[i], name)) encoder = open(hardware.list[i], name, true);
        }
    }
    if (!encoder) {
        const Listed software(kSoftware);
        for (UINT32 i = 0; !encoder && i < software.count; ++i) encoder = open(software.list[i], name_of(software.list[i]), false);
    }
    if (!encoder) encoder = open(nullptr, "Microsoft-software", false);
    if (!encoder) *why = reasons.empty() ? "Windows has no H.264 encoder" : reasons;
    return encoder;
}

}  // namespace android
