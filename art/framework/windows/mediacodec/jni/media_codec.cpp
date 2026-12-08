// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The host MediaCodec (art/framework/MEDIA-HOST.md, milestone 2): libstagefright's
// MediaCodec API (jni/media/stagefright/MediaCodec.h) over the original Codec2
// components of the platform component store, in the app's process. It plays
// the role CCodec and CCodecBufferChannel play on Android with the Codec2 HAL
// service, for decoders with linear (byte) buffers:
// - input buffers are host buffers the client fills; queueing one copies its
//   bytes into a linear block of the basic linear block pool (CCodec's
//   "linear input buffers" copy the same way) and queues a C2Work, with
//   FLAG_CODEC_CONFIG / FLAG_END_OF_STREAM from the client's flags;
// - the format's codec-specific data (csd-0, csd-1, ...) is queued first as
//   codec-config work when the codec starts, as MediaCodec does;
// - output linear blocks are copied into output buffers in the order the
//   component completes work; the first output, and any output after the
//   component reports a new sample rate, channel count or PCM encoding, is
//   preceded by INFO_FORMAT_CHANGED (sync) or onOutputFormatChanged (async);
// - an input slot returns to the client when its work completes (back
//   pressure like CCodec's pipeline watcher);
// - synchronous (dequeue) and asynchronous (setCallback) modes.
// Not served here: surfaces (video, milestone 3), encoders and input surfaces
// (no encoder components are linked), crypto and descramblers (no DRM/CAS
// HAL), the block model (queueBuffer/queueLinearBlock), vendor parameters,
// codec resources.
#include <media/stagefright/MediaCodec.h>

#include <C2Buffer.h>
#include <C2Component.h>
#include <C2Config.h>
#include <C2PlatformSupport.h>
#include <C2Work.h>
#include <media/MediaCodecBuffer.h>
#include <media/MediaMetricsItem.h>
#include <media/stagefright/foundation/MediaDefs.h>
#include <media/stagefright/PersistentSurface.h>
#include <mediadrm/ICrypto.h>
#include <android/hardware/cas/native/1.0/IDescrambler.h>
#include <gui/Surface.h>
#include <media/stagefright/MediaCodecConstants.h>
#include <media/stagefright/MediaCodecList.h>
#include <media/stagefright/MediaErrors.h>
#include <media/stagefright/foundation/ABuffer.h>
#include <media/stagefright/foundation/ALooper.h>
#include <media/stagefright/foundation/AString.h>
#include <utils/Log.h>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>

extern "C" void AndroDosMediaHostInit();

namespace android {

namespace {
constexpr size_t kInputSlots = 4;
constexpr size_t kDefaultInputSize = 8192;
constexpr int32_t kActionFatal = 0;   // CodecException: neither transient nor recoverable

std::vector<std::shared_ptr<const C2Component::Traits>> ComponentList() {
    AndroDosMediaHostInit();
    std::vector<std::shared_ptr<const C2Component::Traits>> list = GetCodec2PlatformComponentStore()->listComponents();
    std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a->rank < b->rank; });
    return list;
}

int64_t elapsed(std::chrono::steady_clock::time_point since) {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - since).count();
}
}  // namespace

struct MediaCodec::Host : public C2Component::Listener, public std::enable_shared_from_this<MediaCodec::Host> {
    enum State { CREATED, CONFIGURED, STARTED, RELEASED };
    struct Output {
        sp<MediaCodecBuffer> buffer;
        int64_t timeUs = 0;
        uint32_t flags = 0;
        bool client = false;   // dequeued by the client, not yet released
        bool used = false;
    };
    struct Ready {
        bool format = false;   // a format change, or an output buffer
        size_t index = 0;
        sp<AMessage> newFormat;
    };

    std::mutex lock;
    std::condition_variable changed;
    State state = CREATED;
    AString name;
    std::string mediaType;
    std::shared_ptr<C2Component> component;
    std::shared_ptr<C2BlockPool> pool;
    sp<AMessage> inputFormat, outputFormat, pendingFormat;
    bool formatAnnounced = false;
    std::vector<sp<ABuffer>> csd;
    std::vector<sp<MediaCodecBuffer>> inputs;
    std::vector<bool> inputWithClient;
    std::deque<size_t> freeInputs;
    std::map<uint64_t, ssize_t> inFlight;   // frame index -> input slot (-1: none)
    std::vector<Output> outputs;
    // The output array last given by getOutputBuffers (the deprecated array
    // API the NDK's synchronous AMediaCodec uses): while it is current, a
    // buffer it does not hold is announced with INFO_OUTPUT_BUFFERS_CHANGED.
    std::vector<const MediaCodecBuffer*> outputArray;
    bool outputArrayGiven = false;
    std::deque<Ready> ready;
    uint64_t frameIndex = 0;
    status_t stickyError = OK;
    bool inputEnded = false;
    bool resumePending = false;   // flushed in asynchronous mode: start() resumes
    sp<AMessage> callback;
    uint32_t sampleRate = 0, channelCount = 0;
    int32_t pcmEncoding = kAudioEncodingPcm16bit;

    // C2Component::Listener (component threads).
    void onWorkDone_nb(std::weak_ptr<C2Component>, std::list<std::unique_ptr<C2Work>> works) override {
        std::vector<sp<AMessage>> notifications;
        {
            std::lock_guard<std::mutex> guard(lock);
            for (auto& work : works) handleWork(*work, &notifications);
            changed.notify_all();
        }
        for (auto& message : notifications) message->post();
    }
    void onTripped_nb(std::weak_ptr<C2Component>, std::vector<std::shared_ptr<C2SettingResult>>) override {}
    void onError_nb(std::weak_ptr<C2Component>, uint32_t code) override {
        sp<AMessage> notification;
        {
            std::lock_guard<std::mutex> guard(lock);
            ALOGE("component %s reported error %u", name.c_str(), code);
            stickyError = UNKNOWN_ERROR;
            notification = errorMessage(UNKNOWN_ERROR);
            changed.notify_all();
        }
        if (notification) notification->post();
    }

    sp<AMessage> errorMessage(status_t error) {
        if (!callback) return nullptr;
        sp<AMessage> message = callback->dup();
        message->setInt32("callbackID", CB_ERROR);
        message->setInt32("err", error);
        message->setInt32("actionCode", kActionFatal);
        message->setString("detail", "codec error");
        return message;
    }

    sp<AMessage> inputAvailable(size_t index) {
        if (!callback) return nullptr;
        sp<AMessage> message = callback->dup();
        message->setInt32("callbackID", CB_INPUT_AVAILABLE);
        message->setInt32("index", static_cast<int32_t>(index));
        return message;
    }

    void releaseInput(size_t slot, std::vector<sp<AMessage>>* notifications) {
        if (state != STARTED) return;
        if (callback) {
            inputWithClient[slot] = true;
            inputs[slot]->setRange(0, inputs[slot]->capacity());
            notifications->push_back(inputAvailable(slot));
        } else {
            freeInputs.push_back(slot);
        }
    }

    // The format a decoder's PCM output has now (CCodecConfig's raw port keys).
    sp<AMessage> currentOutputFormat() {
        sp<AMessage> format = new AMessage;
        format->setString(KEY_MIME, MIMETYPE_AUDIO_RAW);
        if (sampleRate) format->setInt32(KEY_SAMPLE_RATE, static_cast<int32_t>(sampleRate));
        if (channelCount) format->setInt32(KEY_CHANNEL_COUNT, static_cast<int32_t>(channelCount));
        format->setInt32(KEY_PCM_ENCODING, pcmEncoding);
        return format;
    }

    void queryOutputParameters() {
        C2StreamSampleRateInfo::output rate(0u);
        C2StreamChannelCountInfo::output channels(0u);
        C2StreamPcmEncodingInfo::output encoding(0u);
        std::vector<std::unique_ptr<C2Param>> heap;
        component->intf()->query_vb({&rate, &channels, &encoding}, {}, C2_MAY_BLOCK, &heap);
        if (rate) sampleRate = rate.value;
        if (channels) channelCount = channels.value;
        if (encoding) pcmEncoding = encoding.value == C2Config::PCM_FLOAT ? kAudioEncodingPcmFloat :
                                     encoding.value == C2Config::PCM_8 ? kAudioEncodingPcm8bit : kAudioEncodingPcm16bit;
    }

    size_t outputSlot() {
        for (size_t i = 0; i < outputs.size(); ++i) {
            if (!outputs[i].used) return i;
        }
        outputs.emplace_back();
        return outputs.size() - 1;
    }

    void addOutput(const uint8_t* data, size_t size, int64_t timeUs, uint32_t flags, std::vector<sp<AMessage>>* notifications) {
        const size_t index = outputSlot();
        Output& output = outputs[index];
        if (!output.buffer || output.buffer->capacity() < size) {
            output.buffer = new MediaCodecBuffer(outputFormat, new ABuffer(std::max<size_t>(size, 1)));
        }
        if (size) std::memcpy(output.buffer->base(), data, size);
        output.buffer->setRange(0, size);
        output.buffer->setFormat(outputFormat);
        output.buffer->meta()->setInt64("timeUs", timeUs);
        output.timeUs = timeUs;
        output.flags = flags;
        output.used = true;
        output.client = false;
        if (callback) {
            output.client = true;
            sp<AMessage> message = callback->dup();
            message->setInt32("callbackID", CB_OUTPUT_AVAILABLE);
            message->setInt32("index", static_cast<int32_t>(index));
            message->setSize("offset", 0);
            message->setSize("size", size);
            message->setInt64("timeUs", timeUs);
            message->setInt32("flags", static_cast<int32_t>(flags));
            notifications->push_back(message);
        } else {
            ready.push_back({false, index, nullptr});
        }
    }

    void announceFormat(std::vector<sp<AMessage>>* notifications) {
        sp<AMessage> format = currentOutputFormat();
        if (formatAnnounced && outputFormat && format->countEntries() == outputFormat->countEntries()) {
            int32_t a = 0, b = 0;
            bool same = true;
            for (const char* key : {KEY_SAMPLE_RATE, KEY_CHANNEL_COUNT, KEY_PCM_ENCODING}) {
                const bool x = format->findInt32(key, &a), y = outputFormat->findInt32(key, &b);
                same = same && x == y && a == b;
            }
            if (same) return;
        }
        formatAnnounced = true;
        outputFormat = format;
        if (callback) {
            sp<AMessage> message = callback->dup();
            message->setInt32("callbackID", CB_OUTPUT_FORMAT_CHANGED);
            message->setMessage("format", format);
            notifications->push_back(message);
        } else {
            ready.push_back({true, 0, format});
        }
    }

    void handleWork(C2Work& work, std::vector<sp<AMessage>>* notifications) {
        const uint64_t index = work.input.ordinal.frameIndex.peeku();
        auto found = inFlight.find(index);
        if (found != inFlight.end()) {
            if (found->second >= 0) releaseInput(static_cast<size_t>(found->second), notifications);
            inFlight.erase(found);
        }
        if (work.result != C2_OK && work.result != C2_NOT_FOUND) {
            // C2_NOT_FOUND: work without output (codec config, dropped frame).
            ALOGE("component %s: work %llu failed: %d", name.c_str(), static_cast<unsigned long long>(index), work.result);
            if (stickyError == OK) {
                stickyError = UNKNOWN_ERROR;
                if (sp<AMessage> message = errorMessage(UNKNOWN_ERROR)) notifications->push_back(message);
            }
            return;
        }
        for (auto& worklet : work.worklets) {
            for (auto& update : worklet->output.configUpdate) {
                if (!update) continue;
                if (update->index() == C2StreamSampleRateInfo::output::PARAM_TYPE)
                    sampleRate = static_cast<C2StreamSampleRateInfo::output*>(update.get())->value;
                else if (update->index() == C2StreamChannelCountInfo::output::PARAM_TYPE)
                    channelCount = static_cast<C2StreamChannelCountInfo::output*>(update.get())->value;
            }
            const bool eos = worklet->output.flags & C2FrameData::FLAG_END_OF_STREAM;
            const int64_t timeUs = static_cast<int64_t>(worklet->output.ordinal.timestamp.peekull());
            bool produced = false;
            for (auto& buffer : worklet->output.buffers) {
                if (!buffer) continue;
                for (const C2ConstLinearBlock& block : buffer->data().linearBlocks()) {
                    C2ReadView view = block.map().get();
                    if (view.error() != C2_OK) continue;
                    announceFormat(notifications);
                    addOutput(view.data(), view.capacity(), timeUs, eos ? BUFFER_FLAG_EOS : 0, notifications);
                    produced = true;
                }
            }
            if (eos && !produced) {
                announceFormat(notifications);
                addOutput(nullptr, 0, timeUs, BUFFER_FLAG_EOS, notifications);
            }
        }
    }

    status_t queueWork(ssize_t slot, const uint8_t* data, size_t size, int64_t timeUs, uint32_t flags) {
        auto work = std::make_unique<C2Work>();
        uint32_t c2flags = 0;
        if (flags & BUFFER_FLAG_EOS) c2flags |= C2FrameData::FLAG_END_OF_STREAM;
        if (flags & BUFFER_FLAG_CODECCONFIG) c2flags |= C2FrameData::FLAG_CODEC_CONFIG;
        if (flags & BUFFER_FLAG_DECODE_ONLY) c2flags |= C2FrameData::FLAG_DROP_FRAME;
        work->input.flags = static_cast<C2FrameData::flags_t>(c2flags);
        work->input.ordinal.timestamp = static_cast<uint64_t>(timeUs);
        work->input.ordinal.frameIndex = frameIndex;
        work->input.ordinal.customOrdinal = static_cast<uint64_t>(timeUs);
        if (size) {
            std::shared_ptr<C2LinearBlock> block;
            c2_status_t err = pool->fetchLinearBlock(static_cast<uint32_t>(size), {C2MemoryUsage::CPU_READ, C2MemoryUsage::CPU_WRITE}, &block);
            if (err != C2_OK || !block) return NO_MEMORY;
            C2WriteView view = block->map().get();
            if (view.error() != C2_OK) return NO_MEMORY;
            std::memcpy(view.data(), data, size);
            work->input.buffers.push_back(C2Buffer::CreateLinearBuffer(block->share(0, static_cast<uint32_t>(size), C2Fence())));
        }
        work->worklets.emplace_back(new C2Worklet);
        inFlight[frameIndex] = slot;
        ++frameIndex;
        std::list<std::unique_ptr<C2Work>> items;
        items.push_back(std::move(work));
        const c2_status_t err = component->queue_nb(&items);
        if (err != C2_OK) {
            inFlight.erase(frameIndex - 1);
            return err == C2_BAD_STATE ? INVALID_OPERATION : UNKNOWN_ERROR;
        }
        if (flags & BUFFER_FLAG_EOS) inputEnded = true;
        return OK;
    }
};

MediaCodec::MediaCodec() : mHost(nullptr) {}

MediaCodec::~MediaCodec() {
    if (mHost && mHost->component && mHost->state != Host::RELEASED) {
        mHost->component->release();
    }
}

void MediaCodec::onMessageReceived(const sp<AMessage>&) {}

sp<MediaCodec> MediaCodec::CreateByComponentName(const sp<ALooper>&, const AString& name, status_t* err, pid_t, uid_t) {
    status_t status = NAME_NOT_FOUND;
    sp<MediaCodec> codec;
    for (const auto& traits : ComponentList()) {
        bool match = traits->name == name.c_str();
        for (const auto& alias : traits->aliases) match = match || alias == name.c_str();
        if (!match) continue;
        std::shared_ptr<C2Component> component;
        if (GetCodec2PlatformComponentStore()->createComponent(traits->name, &component) != C2_OK || !component) {
            status = NO_INIT;
            break;
        }
        codec = new MediaCodec();
        codec->mHost = std::make_unique<Host>();
        Host& host = *codec->mHost;
        host.name = traits->name.c_str();
        host.mediaType = traits->mediaType;
        host.component = component;
        // The listener is the host itself; the codec outlives its component's callbacks (release() first).
        std::shared_ptr<Host> listener(codec->mHost.get(), [](Host*) {});
        component->setListener_vb(listener, C2_MAY_BLOCK);
        GetCodec2BlockPool(C2BlockPool::BASIC_LINEAR, component, &host.pool);
        status = host.pool ? OK : NO_INIT;
        if (status != OK) codec.clear();
        break;
    }
    if (err) *err = status;
    return codec;
}

sp<MediaCodec> MediaCodec::CreateByType(const sp<ALooper>& looper, const AString& mime, bool encoder, status_t* err, pid_t pid,
                                        uid_t uid) {
    return CreateByType(looper, mime, encoder, err, pid, uid, nullptr);
}

sp<MediaCodec> MediaCodec::CreateByType(const sp<ALooper>& looper, const AString& mime, bool encoder, status_t* err, pid_t pid,
                                        uid_t uid, sp<AMessage>) {
    // MediaCodecList::findMatchingCodecs's order: the components by rank.
    for (const auto& traits : ComponentList()) {
        const bool isEncoder = traits->kind == C2Component::KIND_ENCODER;
        if (isEncoder != encoder || strcasecmp(traits->mediaType.c_str(), mime.c_str())) continue;
        sp<MediaCodec> codec = CreateByComponentName(looper, AString(traits->name.c_str()), err, pid, uid);
        if (codec) return codec;
    }
    if (err) *err = NAME_NOT_FOUND;
    return nullptr;
}

sp<PersistentSurface> MediaCodec::CreatePersistentInputSurface() { return nullptr; }

status_t MediaCodec::getGloballyAvailableResources(std::vector<GlobalResourceInfo>&) { return INVALID_OPERATION; }

status_t MediaCodec::configure(const sp<AMessage>& format, const sp<Surface>& nativeWindow, const sp<ICrypto>& crypto, uint32_t flags) {
    return configure(format, nativeWindow, crypto, nullptr, flags);
}

status_t MediaCodec::configure(const sp<AMessage>& format, const sp<Surface>&, const sp<ICrypto>& crypto,
                               const sp<IDescrambler>& descrambler, uint32_t flags) {
    if (!mHost) return NO_INIT;
    Host& host = *mHost;
    std::lock_guard<std::mutex> guard(host.lock);
    if (host.state != Host::CREATED) return INVALID_OPERATION;
    if (crypto || descrambler) return ERROR_UNSUPPORTED;           // no DRM or CAS HAL
    if (flags & (CONFIGURE_FLAG_ENCODE | CONFIGURE_FLAG_USE_BLOCK_MODEL)) return ERROR_UNSUPPORTED;
    if (!format) return BAD_VALUE;
    AString mime;
    if (format->findString(KEY_MIME, &mime) && strcasecmp(mime.c_str(), host.mediaType.c_str())) {
        ALOGW("%s configured for %s", host.name.c_str(), mime.c_str());
    }
    // The coded and raw port parameters CCodecConfig sets from a decoder's
    // format (KEY_SAMPLE_RATE, KEY_CHANNEL_COUNT, KEY_PCM_ENCODING,
    // KEY_IS_ADTS); a component keeps its own value where it rejects one.
    std::vector<std::unique_ptr<C2Param>> params;
    int32_t value = 0;
    if (format->findInt32(KEY_SAMPLE_RATE, &value) && value > 0) {
        params.emplace_back(new C2StreamSampleRateInfo::output(0u, static_cast<uint32_t>(value)));
    }
    if (format->findInt32(KEY_CHANNEL_COUNT, &value) && value > 0) {
        params.emplace_back(new C2StreamChannelCountInfo::output(0u, static_cast<uint32_t>(value)));
    }
    if (format->findInt32(KEY_PCM_ENCODING, &value)) {
        params.emplace_back(new C2StreamPcmEncodingInfo::output(0u, value == kAudioEncodingPcmFloat ? C2Config::PCM_FLOAT :
                                                                    value == kAudioEncodingPcm8bit ? C2Config::PCM_8 : C2Config::PCM_16));
    }
    if (format->findInt32(KEY_IS_ADTS, &value)) {
        params.emplace_back(new C2StreamAacFormatInfo::input(0u, value ? C2Config::AAC_PACKAGING_ADTS : C2Config::AAC_PACKAGING_RAW));
    }
    std::vector<C2Param*> pointers;
    for (auto& param : params) pointers.push_back(param.get());
    std::vector<std::unique_ptr<C2SettingResult>> failures;
    if (!pointers.empty()) host.component->intf()->config_vb(pointers, C2_MAY_BLOCK, &failures);
    host.csd.clear();
    for (int i = 0;; ++i) {
        sp<ABuffer> buffer;
        if (!format->findBuffer(AStringPrintf("csd-%d", i).c_str(), &buffer) || buffer == nullptr) break;
        host.csd.push_back(buffer);
    }
    size_t inputSize = kDefaultInputSize;
    C2StreamMaxBufferSizeInfo::input maxSize(0u);
    std::vector<std::unique_ptr<C2Param>> heap;
    if (host.component->intf()->query_vb({&maxSize}, {}, C2_MAY_BLOCK, &heap) == C2_OK && maxSize && maxSize.value > inputSize) {
        inputSize = maxSize.value;
    }
    if (format->findInt32(KEY_MAX_INPUT_SIZE, &value) && value > 0 && static_cast<size_t>(value) > inputSize) inputSize = value;
    for (const sp<ABuffer>& buffer : host.csd) inputSize = std::max(inputSize, buffer->size());
    host.inputFormat = format->dup();
    host.queryOutputParameters();
    host.outputFormat = host.currentOutputFormat();
    host.inputs.clear();
    host.inputWithClient.assign(kInputSlots, false);
    for (size_t i = 0; i < kInputSlots; ++i) host.inputs.push_back(new MediaCodecBuffer(host.inputFormat, new ABuffer(inputSize)));
    host.state = Host::CONFIGURED;
    return OK;
}

status_t MediaCodec::getRequiredResources(std::vector<InstanceResourceInfo>&) { return INVALID_OPERATION; }
status_t MediaCodec::releaseCrypto() { return OK; }

status_t MediaCodec::setCallback(const sp<AMessage>& callback) {
    if (!mHost) return NO_INIT;
    std::lock_guard<std::mutex> guard(mHost->lock);
    if (mHost->state == Host::STARTED) return INVALID_OPERATION;
    mHost->callback = callback;
    return OK;
}

status_t MediaCodec::setOnFrameRenderedNotification(const sp<AMessage>&) { return OK; }
status_t MediaCodec::setOnFirstTunnelFrameReadyNotification(const sp<AMessage>&) { return OK; }
status_t MediaCodec::createInputSurface(sp<IGraphicBufferProducer>*) { return ERROR_UNSUPPORTED; }
status_t MediaCodec::setInputSurface(const sp<PersistentSurface>&) { return ERROR_UNSUPPORTED; }

status_t MediaCodec::start() {
    if (!mHost) return NO_INIT;
    Host& host = *mHost;
    std::vector<sp<AMessage>> notifications;
    {
        std::lock_guard<std::mutex> guard(host.lock);
        if (host.state == Host::STARTED && host.resumePending) {
            host.resumePending = false;
            for (size_t i = 0; i < host.inputs.size(); ++i) host.releaseInput(i, &notifications);
            goto post;
        }
        if (host.state != Host::CONFIGURED) return INVALID_OPERATION;
        if (host.component->start() != C2_OK) return UNKNOWN_ERROR;
        host.state = Host::STARTED;
        host.stickyError = OK;
        host.inputEnded = false;
        host.formatAnnounced = false;
        host.ready.clear();
        for (auto& output : host.outputs) output = Host::Output();
        host.freeInputs.clear();
        // The codec-specific data of the format, ahead of any client input.
        for (const sp<ABuffer>& buffer : host.csd) {
            status_t err = host.queueWork(-1, buffer->data(), buffer->size(), 0, BUFFER_FLAG_CODECCONFIG);
            if (err != OK) return err;
        }
        for (size_t i = 0; i < host.inputs.size(); ++i) host.releaseInput(i, &notifications);
    }
post:
    for (auto& message : notifications) message->post();
    return OK;
}

status_t MediaCodec::stop() {
    if (!mHost) return NO_INIT;
    Host& host = *mHost;
    std::unique_lock<std::mutex> guard(host.lock);
    if (host.state != Host::STARTED && host.state != Host::CONFIGURED) return INVALID_OPERATION;
    const bool started = host.state == Host::STARTED;
    host.state = Host::CREATED;
    host.resumePending = false;
    guard.unlock();
    if (started) host.component->stop();
    guard.lock();
    host.inFlight.clear();
    host.ready.clear();
    host.freeInputs.clear();
    host.changed.notify_all();
    return OK;
}

status_t MediaCodec::reset() {
    status_t err = stop();
    (void)err;
    if (mHost) {
        std::lock_guard<std::mutex> guard(mHost->lock);
        mHost->state = Host::CREATED;
        mHost->callback.clear();
        mHost->stickyError = OK;
    }
    return OK;
}

status_t MediaCodec::release() {
    if (!mHost) return OK;
    Host& host = *mHost;
    std::unique_lock<std::mutex> guard(host.lock);
    if (host.state == Host::RELEASED) return OK;
    const bool started = host.state == Host::STARTED;
    host.state = Host::RELEASED;
    guard.unlock();
    if (started) host.component->stop();
    host.component->release();
    guard.lock();
    host.changed.notify_all();
    return OK;
}

status_t MediaCodec::releaseAsync(const sp<AMessage>& notify) {
    status_t err = release();
    if (notify) notify->post();
    return err;
}

status_t MediaCodec::flush() {
    if (!mHost) return NO_INIT;
    Host& host = *mHost;
    std::unique_lock<std::mutex> guard(host.lock);
    if (host.state != Host::STARTED) return INVALID_OPERATION;
    guard.unlock();
    std::list<std::unique_ptr<C2Work>> flushed;
    host.component->flush_sm(C2Component::FLUSH_COMPONENT, &flushed);
    guard.lock();
    host.inFlight.clear();
    host.ready.clear();
    for (auto& output : host.outputs) output = Host::Output();
    host.freeInputs.clear();
    host.inputEnded = false;
    host.formatAnnounced = true;   // the format stays; MediaCodec does not announce it again after a flush
    std::fill(host.inputWithClient.begin(), host.inputWithClient.end(), false);
    if (!host.callback) {
        for (size_t i = 0; i < host.inputs.size(); ++i) host.freeInputs.push_back(i);
    } else {
        // Asynchronous mode resumes with start() (MediaCodec.flush's
        // contract); the component keeps running.
        host.resumePending = true;
    }
    host.changed.notify_all();
    return OK;
}

status_t MediaCodec::queueInputBuffer(size_t index, size_t offset, size_t size, int64_t presentationTimeUs, uint32_t flags,
                                      AString* errorDetailMsg) {
    if (!mHost) return NO_INIT;
    Host& host = *mHost;
    std::lock_guard<std::mutex> guard(host.lock);
    if (host.state != Host::STARTED) return INVALID_OPERATION;
    if (host.stickyError != OK) return host.stickyError;
    if (index >= host.inputs.size() || !host.inputWithClient[index]) {
        if (errorDetailMsg) *errorDetailMsg = "invalid input buffer index";
        return BAD_INDEX;
    }
    const sp<MediaCodecBuffer>& buffer = host.inputs[index];
    if (offset > buffer->capacity() || size > buffer->capacity() - offset) return BAD_VALUE;
    if (host.inputEnded) return INVALID_OPERATION;
    host.inputWithClient[index] = false;
    status_t err = host.queueWork(static_cast<ssize_t>(index), buffer->base() + offset, size, presentationTimeUs, flags);
    if (err != OK) {
        host.inputWithClient[index] = true;
        if (errorDetailMsg) *errorDetailMsg = "the component refused the input";
    }
    return err;
}

status_t MediaCodec::queueInputBuffers(size_t index, size_t offset, size_t size, const sp<BufferInfosWrapper>& infos, AString* error) {
    // Large audio frames: several access units in one buffer, each queued as
    // its own work here (the components of this milestone take one each).
    if (!infos || infos->value.empty()) return BAD_VALUE;
    size_t at = offset;
    status_t err = OK;
    for (size_t i = 0; i < infos->value.size() && err == OK; ++i) {
        const AccessUnitInfo& unit = infos->value[i];
        if (i + 1 < infos->value.size()) {
            // Every unit but the last goes through a fresh input slot copy.
            std::lock_guard<std::mutex> guard(mHost->lock);
            if (unit.mSize > size) return BAD_VALUE;
            err = mHost->queueWork(-1, mHost->inputs[index]->base() + at, unit.mSize, unit.mTimestamp, unit.mFlags);
        } else {
            err = queueInputBuffer(index, at, unit.mSize, unit.mTimestamp, unit.mFlags, error);
        }
        at += unit.mSize;
        size -= std::min<size_t>(size, unit.mSize);
    }
    return err;
}

status_t MediaCodec::queueSecureInputBuffer(size_t, size_t, const CryptoPlugin::SubSample*, size_t, const uint8_t[16],
                                            const uint8_t[16], CryptoPlugin::Mode, const CryptoPlugin::Pattern&, int64_t, uint32_t,
                                            AString* errorDetailMsg) {
    if (errorDetailMsg) *errorDetailMsg = "no crypto session (no DRM HAL in this engine)";
    return ERROR_UNSUPPORTED;
}

status_t MediaCodec::queueSecureInputBuffers(size_t, size_t, size_t, const sp<BufferInfosWrapper>&, const sp<CryptoInfosWrapper>&,
                                             AString* errorDetailMsg) {
    if (errorDetailMsg) *errorDetailMsg = "no crypto session (no DRM HAL in this engine)";
    return ERROR_UNSUPPORTED;
}

status_t MediaCodec::queueBuffer(size_t, const std::shared_ptr<C2Buffer>&, const sp<BufferInfosWrapper>&, const sp<AMessage>&,
                                 AString* errorDetailMsg) {
    if (errorDetailMsg) *errorDetailMsg = "block model is not configured";
    return INVALID_OPERATION;
}

status_t MediaCodec::queueEncryptedBuffer(size_t, const sp<hardware::HidlMemory>&, size_t, size_t, const sp<BufferInfosWrapper>&,
                                          const sp<CryptoInfosWrapper>&, const sp<AMessage>&, AString* errorDetailMsg) {
    if (errorDetailMsg) *errorDetailMsg = "no crypto session (no DRM HAL in this engine)";
    return ERROR_UNSUPPORTED;
}

std::shared_ptr<C2Buffer> MediaCodec::decrypt(const std::shared_ptr<C2Buffer>&, const CryptoPlugin::SubSample*, size_t,
                                              const uint8_t[16], const uint8_t[16], CryptoPlugin::Mode, const CryptoPlugin::Pattern&) {
    return nullptr;
}

status_t MediaCodec::dequeueInputBuffer(size_t* index, int64_t timeoutUs) {
    if (!mHost) return NO_INIT;
    Host& host = *mHost;
    std::unique_lock<std::mutex> guard(host.lock);
    if (host.callback) return INVALID_OPERATION;
    const auto since = std::chrono::steady_clock::now();
    for (;;) {
        if (host.state != Host::STARTED) return INVALID_OPERATION;
        if (host.stickyError != OK) return host.stickyError;
        if (!host.freeInputs.empty()) {
            *index = host.freeInputs.front();
            host.freeInputs.pop_front();
            host.inputWithClient[*index] = true;
            host.inputs[*index]->setRange(0, host.inputs[*index]->capacity());
            return OK;
        }
        if (timeoutUs == 0) return -EAGAIN;
        if (timeoutUs > 0) {
            const int64_t left = timeoutUs - elapsed(since);
            if (left <= 0) return -EAGAIN;
            host.changed.wait_for(guard, std::chrono::microseconds(left));
        } else {
            host.changed.wait(guard);
        }
    }
}

status_t MediaCodec::dequeueOutputBuffer(size_t* index, size_t* offset, size_t* size, int64_t* presentationTimeUs, uint32_t* flags,
                                         int64_t timeoutUs) {
    if (!mHost) return NO_INIT;
    Host& host = *mHost;
    std::unique_lock<std::mutex> guard(host.lock);
    if (host.callback) return INVALID_OPERATION;
    const auto since = std::chrono::steady_clock::now();
    for (;;) {
        if (host.state != Host::STARTED) return INVALID_OPERATION;
        if (!host.ready.empty()) {
            Host::Ready next = host.ready.front();
            if (!next.format && host.outputArrayGiven &&
                (next.index >= host.outputArray.size() || host.outputArray[next.index] != host.outputs[next.index].buffer.get())) {
                // The client's array lacks this buffer: it fetches a new one.
                host.outputArrayGiven = false;
                return INFO_OUTPUT_BUFFERS_CHANGED;
            }
            host.ready.pop_front();
            if (next.format) {
                host.pendingFormat = next.newFormat;
                return INFO_FORMAT_CHANGED;
            }
            Host::Output& output = host.outputs[next.index];
            output.client = true;
            *index = next.index;
            *offset = output.buffer->offset();
            *size = output.buffer->size();
            *presentationTimeUs = output.timeUs;
            *flags = output.flags;
            return OK;
        }
        if (host.stickyError != OK) return host.stickyError;
        if (timeoutUs == 0) return -EAGAIN;
        if (timeoutUs > 0) {
            const int64_t left = timeoutUs - elapsed(since);
            if (left <= 0) return -EAGAIN;
            host.changed.wait_for(guard, std::chrono::microseconds(left));
        } else {
            host.changed.wait(guard);
        }
    }
}

status_t MediaCodec::renderOutputBufferAndRelease(size_t index, int64_t) { return releaseOutputBuffer(index); }
status_t MediaCodec::renderOutputBufferAndRelease(size_t index) { return releaseOutputBuffer(index); }

status_t MediaCodec::releaseOutputBuffer(size_t index) {
    if (!mHost) return NO_INIT;
    Host& host = *mHost;
    std::lock_guard<std::mutex> guard(host.lock);
    if (host.state != Host::STARTED) return INVALID_OPERATION;
    if (index >= host.outputs.size() || !host.outputs[index].used || !host.outputs[index].client) return BAD_INDEX;
    host.outputs[index].used = false;
    host.outputs[index].client = false;
    return OK;
}

status_t MediaCodec::signalEndOfInputStream() { return INVALID_OPERATION; }   // only with an input surface

status_t MediaCodec::getOutputFormat(sp<AMessage>* format) const {
    if (!mHost) return NO_INIT;
    std::lock_guard<std::mutex> guard(mHost->lock);
    if (mHost->state != Host::CONFIGURED && mHost->state != Host::STARTED) return INVALID_OPERATION;
    *format = mHost->pendingFormat ? mHost->pendingFormat : mHost->outputFormat;
    return OK;
}

status_t MediaCodec::getInputFormat(sp<AMessage>* format) const {
    if (!mHost) return NO_INIT;
    std::lock_guard<std::mutex> guard(mHost->lock);
    if (mHost->state != Host::CONFIGURED && mHost->state != Host::STARTED) return INVALID_OPERATION;
    *format = mHost->inputFormat;
    return OK;
}

status_t MediaCodec::getInputBuffers(Vector<sp<MediaCodecBuffer>>* buffers) const {
    if (!mHost) return NO_INIT;
    std::lock_guard<std::mutex> guard(mHost->lock);
    if (mHost->state != Host::STARTED || mHost->callback) return INVALID_OPERATION;
    buffers->clear();
    for (const auto& buffer : mHost->inputs) buffers->push_back(buffer);
    return OK;
}

status_t MediaCodec::getOutputBuffers(Vector<sp<MediaCodecBuffer>>* buffers) const {
    // Output buffers are made as the component produces output. As CCodec
    // turns its flexible output buffers into an array when a client asks for
    // one, the array is the output slots made so far (an entry for every
    // index dequeueOutputBuffer has returned); a later slot or a reallocated
    // buffer is announced with INFO_OUTPUT_BUFFERS_CHANGED.
    if (!mHost) return NO_INIT;
    std::lock_guard<std::mutex> guard(mHost->lock);
    if (mHost->state != Host::STARTED || mHost->callback) return INVALID_OPERATION;
    buffers->clear();
    mHost->outputArray.clear();
    for (const auto& output : mHost->outputs) {
        buffers->push_back(output.buffer);
        mHost->outputArray.push_back(output.buffer.get());
    }
    mHost->outputArrayGiven = true;
    return OK;
}

status_t MediaCodec::getOutputBuffer(size_t index, sp<MediaCodecBuffer>* buffer) {
    if (!mHost) return NO_INIT;
    std::lock_guard<std::mutex> guard(mHost->lock);
    if (mHost->state != Host::STARTED) return INVALID_OPERATION;
    if (index >= mHost->outputs.size() || !mHost->outputs[index].used || !mHost->outputs[index].client) return BAD_INDEX;
    *buffer = mHost->outputs[index].buffer;
    return OK;
}

status_t MediaCodec::getOutputFormat(size_t index, sp<AMessage>* format) {
    sp<MediaCodecBuffer> buffer;
    status_t err = getOutputBuffer(index, &buffer);
    if (err == OK) *format = buffer->format();
    return err;
}

status_t MediaCodec::getInputBuffer(size_t index, sp<MediaCodecBuffer>* buffer) {
    if (!mHost) return NO_INIT;
    std::lock_guard<std::mutex> guard(mHost->lock);
    if (mHost->state != Host::STARTED) return INVALID_OPERATION;
    if (index >= mHost->inputs.size() || !mHost->inputWithClient[index]) return BAD_INDEX;
    *buffer = mHost->inputs[index];
    return OK;
}

status_t MediaCodec::setSurface(const sp<Surface>&) { return ERROR_UNSUPPORTED; }
status_t MediaCodec::detachOutputSurface() { return ERROR_UNSUPPORTED; }
status_t MediaCodec::requestIDRFrame() { return ERROR_UNSUPPORTED; }
void MediaCodec::requestActivityNotification(const sp<AMessage>&) {}

status_t MediaCodec::getName(AString* componentName) const {
    if (!mHost) return NO_INIT;
    *componentName = mHost->name;
    return OK;
}

status_t MediaCodec::getCodecInfo(sp<MediaCodecInfo>* codecInfo) const {
    if (!mHost) return NO_INIT;
    sp<IMediaCodecList> list = MediaCodecList::getInstance();
    if (list == nullptr) return NO_INIT;
    const ssize_t index = list->findCodecByName(mHost->name.c_str());
    if (index < 0) return NAME_NOT_FOUND;
    *codecInfo = list->getCodecInfo(static_cast<size_t>(index));
    return OK;
}

status_t MediaCodec::getMetrics(mediametrics_handle_t& reply) {
    // MediaCodec's metrics item (the keys of MediaCodec.MetricsConstants that apply).
    auto* item = mediametrics::Item::create("codec");
    if (mHost) {
        item->setCString("android.media.mediacodec.codec", mHost->name.c_str());
        item->setCString("android.media.mediacodec.mime", mHost->mediaType.c_str());
        item->setCString("android.media.mediacodec.mode", "audio");
        item->setInt32("android.media.mediacodec.encoder", 0);
        item->setInt32("android.media.mediacodec.secure", 0);
        if (mHost->sampleRate) item->setInt32("android.media.mediacodec.sampleRate", static_cast<int32_t>(mHost->sampleRate));
        if (mHost->channelCount) item->setInt32("android.media.mediacodec.channelCount", static_cast<int32_t>(mHost->channelCount));
    }
    delete mediametrics::Item::convert(reply);
    reply = mediametrics::Item::convert(item);
    return OK;
}

status_t MediaCodec::setParameters(const sp<AMessage>&) {
    // Audio decoders take no run-time parameters the app may set here
    // (vendor parameters are not served).
    return OK;
}

status_t MediaCodec::querySupportedVendorParameters(std::vector<std::string>* names) {
    names->clear();
    return OK;
}
status_t MediaCodec::describeParameter(const std::string&, CodecParameterDescriptor*) { return NAME_NOT_FOUND; }
status_t MediaCodec::subscribeToVendorParameters(const std::vector<std::string>&) { return OK; }
status_t MediaCodec::unsubscribeFromVendorParameters(const std::vector<std::string>&) { return OK; }

size_t MediaCodec::CreateFramesRenderedMessage(const std::list<RenderedFrameInfo>&, sp<AMessage>&) { return 0; }
size_t MediaCodec::CreateFramesRenderedMessage(const std::list<FrameRenderTracker::Info>&, sp<AMessage>&) { return 0; }

status_t MediaCodec::CanFetchLinearBlock(const std::vector<std::string>&, bool* isCompatible) {
    *isCompatible = false;   // the block model is not served (see the header)
    return OK;
}
std::shared_ptr<C2LinearBlock> MediaCodec::FetchLinearBlock(size_t, const std::vector<std::string>&) { return nullptr; }
status_t MediaCodec::CanFetchGraphicBlock(const std::vector<std::string>&, bool* isCompatible) {
    *isCompatible = false;
    return OK;
}
std::shared_ptr<C2GraphicBlock> MediaCodec::FetchGraphicBlock(int32_t, int32_t, int32_t, uint64_t, const std::vector<std::string>&) {
    return nullptr;
}

}  // namespace android
