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
// Milestone 3 (video decoders): the picture size from the format, decoded
// pictures (graphic blocks of the host gralloc, c2_graphic.cpp) given to a
// byte-buffer client as CCodec's RawGraphicOutputBuffers give them
// (video_output.h: the mapped block or a copy, with its MediaImage2, stride,
// slice height and crop in the output format), or rendered to an output
// Surface (SurfaceRenderer: the compositor queue of a SurfaceView or window,
// at the picture's presentation time).
// Encoders are not Codec2 components here but host ones (encoder/host_encoder.h:
// AAC, and H.264 through Windows' own encoder), with byte buffers or, for
// pictures, an input Surface; MediaCodec::Host keeps their slots and states.
// Not served here: crypto and descramblers (no DRM/CAS HAL), the block model
// (queueBuffer/queueLinearBlock), tunnelling, vendor parameters, codec
// resources.
#include <algorithm>
#include <media/stagefright/MediaCodec.h>

#include <C2Buffer.h>
#include <C2Component.h>
#include <C2Config.h>
#include <C2PlatformSupport.h>
#include <C2Work.h>
#include <media/MediaCodecBuffer.h>
#include <media/hardware/VideoAPI.h>
#include "video_output.h"
#include "host_surface.h"
#include "encoder/host_encoder.h"
#include <libyuv.h>
#include <utils/Timers.h>
#include <thread>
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

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>

extern "C" void AndroDosMediaHostInit();
extern "C" void AndroDosMediaWaitUntil(int64_t monotonicNs);   // media_host.cpp
extern "C" int androidSetThreadPriority(pid_t tid, int priority);   // media_host.cpp
extern "C" void AndroDosMediaCpuTimes(int64_t* idleUs, int64_t* processUs);   // media_host.cpp

namespace android {

namespace {
constexpr size_t kInputSlots = 4;
// Pictures a decoder may have out (waiting for the client, or with it), alone and together with those still in the
// component, before its input buffers stay here: about as many as CCodec's output slots for a software decoder. Without it a
// player that shows a picture at its time, and has more to decode, gets every picture it has the data of: 3 MB each at 1080p.
constexpr size_t kMostPictures = 12, kMostInVideo = 20;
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

// Milestone 3: pictures rendered to an output Surface. The thread is the
// codec's BufferQueue producer: it waits until a picture's presentation time
// (renderOutputBufferAndRelease's timestamp, CLOCK_MONOTONIC as System.nanoTime
// and ALooper::GetNowUs read it; SurfaceFlinger presents a buffer no earlier
// than its desired present time), converts it to the queue's BGRA at the
// queue's size (libyuv: the stream's colour matrix and range, scaled to fit,
// as SurfaceFlinger scales a buffer to its layer; an ImageReader gets the
// picture's own size, whatever it was made with) and queues it to the
// compositor. It is attached to the VM, as the compositor's commit calls Java.
class SurfaceRenderer {
public:
    SurfaceRenderer(sp<HostSurfaceProducer> producer, std::string codec) : mProducer(std::move(producer)), mCodec(std::move(codec)) {
        mThread = std::thread([this] { run(); });
    }
    ~SurfaceRenderer() {
        {
            std::lock_guard<std::mutex> guard(mLock);
            mStop = true;
        }
        mChanged.notify_all();
        if (mThread.joinable()) mThread.join();
        // One line per run of increasing presentation times (a seek or a
        // flush back starts the next): the pictures shown, those shown more
        // than 50 ms after their presentation time, and how far the time a
        // picture was shown drifted from its media time across the run after
        // its first picture (constant for pictures paced by the player's
        // clock, which NuPlayer anchors on the sound's played position).
        for (size_t i = 0; i < mSegments.size(); ++i) {
            const Segment& g = mSegments[i];
            std::fprintf(stderr, "ANDRODOS_VIDEO_RENDER codec=%s segment=%zu frames=%llu first_pts_us=%lld last_pts_us=%lld late_frames=%llu "
                         "skew_spread_us=%lld dropped=%llu\n", mCodec.c_str(), i + 1, static_cast<unsigned long long>(g.frames),
                         static_cast<long long>(g.firstPtsUs), static_cast<long long>(g.lastPtsUs), static_cast<unsigned long long>(g.late),
                         static_cast<long long>(g.maxSkewUs - g.minSkewUs), static_cast<unsigned long long>(g.dropped));
        }
        std::fflush(stderr);
    }
    void render(std::shared_ptr<C2Buffer> buffer, int64_t ptsUs, int64_t presentNs) {
        note(ptsUs, true, presentNs);
        {
            std::lock_guard<std::mutex> guard(mLock);
            mQueue.push_back(Job{std::move(buffer), ptsUs, presentNs});
        }
        mChanged.notify_all();
    }
    // The client's decision for each picture (NuPlayer's renderer renders a
    // picture with its presentation time or drops it as too late), the
    // first 64 of the codec: when, and for a rendered one how far ahead of
    // its presentation time (negative: late). For the media tests, with the
    // processors' idle time and this process's processor time so far: over a
    // gap between two pictures they tell threads that waited for something
    // (idle grows by the gap on every processor) from threads that had no
    // processor (it does not).
    void note(int64_t ptsUs, bool rendered, int64_t presentNs) {
        if (mNotes.fetch_add(1) >= 64) return;
        const int64_t nowNs = systemTime(SYSTEM_TIME_MONOTONIC);
        int64_t idleUs = -1, processUs = -1;
        AndroDosMediaCpuTimes(&idleUs, &processUs);
        std::fprintf(stderr, "ANDRODOS_VIDEO_FRAME codec=%s pts_us=%lld render=%d at_us=%lld ahead_us=%lld idle_us=%lld cpu_us=%lld\n", mCodec.c_str(),
                     static_cast<long long>(ptsUs), rendered ? 1 : 0, static_cast<long long>(nowNs / 1000),
                     rendered && presentNs > 0 ? static_cast<long long>((presentNs - nowNs) / 1000) : 0LL,
                     static_cast<long long>(idleUs), static_cast<long long>(processUs));
        std::fflush(stderr);
    }

private:
    struct Job {
        std::shared_ptr<C2Buffer> buffer;
        int64_t ptsUs;
        int64_t presentNs;
    };
    void run() {
        JavaVM* vm = AndroDosMediaJavaVm();
        JNIEnv* env = nullptr;
        JavaVMAttachArgs args{JNI_VERSION_1_4, const_cast<char*>("media-render"), nullptr};
        const bool attached = vm && vm->AttachCurrentThreadAsDaemon(&env, &args) == JNI_OK;
        // SurfaceFlinger's main thread, whose part this is, runs so.
        androidSetThreadPriority(0, ANDROID_PRIORITY_URGENT_DISPLAY);
        uint64_t dropped = 0;   // since the last picture shown
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> guard(mLock);
                mChanged.wait(guard, [this] { return mStop || !mQueue.empty(); });
                if (mQueue.empty()) break;
                job = std::move(mQueue.front());
                mQueue.pop_front();
            }
            // Not before its presentation time (at most 1 s ahead).
            AndroDosMediaWaitUntil(job.presentNs);
            // BufferQueueConsumer::acquireBuffer: a window leaves out a picture whose next one is due as well. Not where that
            // time is over a second ago (not a time of this clock), and not for an ImageReader, which asks for no time.
            int windowWidth = 0, windowHeight = 0;
            if (mProducer->size(&windowWidth, &windowHeight)) {
                const int64_t nowNs = systemTime(SYSTEM_TIME_MONOTONIC);
                std::lock_guard<std::mutex> guard(mLock);
                while (!mQueue.empty() && mQueue.front().presentNs <= nowNs && mQueue.front().presentNs >= nowNs - 1000000000LL) {
                    job = std::move(mQueue.front());
                    mQueue.pop_front();
                    ++dropped;
                }
            }
            // Without a VM (the reference tool) the queue is not the compositor's: drawn all the same.
            if ((attached || vm == nullptr) && draw(*job.buffer)) {
                const int64_t postedUs = systemTime(SYSTEM_TIME_MONOTONIC) / 1000;
                const int64_t skew = postedUs - job.ptsUs;
                if (mSegments.empty() || job.ptsUs < mSegments.back().lastPtsUs) {
                    mSegments.push_back(Segment{0, 0, 0, job.ptsUs, job.ptsUs, skew, skew});
                }
                Segment& g = mSegments.back();
                // The drift from the second picture on: the player shows a
                // run's first picture as soon as it is decoded (NuPlayer's
                // renderer, before its clock is anchored to the sound).
                if (g.frames == 1) g.minSkewUs = g.maxSkewUs = skew;
                g.minSkewUs = std::min(g.minSkewUs, skew);
                g.maxSkewUs = std::max(g.maxSkewUs, skew);
                if (job.presentNs > 0 && postedUs * 1000 - job.presentNs > 50000000LL) ++g.late;
                g.lastPtsUs = job.ptsUs;
                ++g.frames;
                g.dropped += dropped;
                dropped = 0;
            }
        }
        if (attached) vm->DetachCurrentThread();
    }
    bool draw(const C2Buffer& buffer) {
        if (buffer.data().type() != C2BufferData::GRAPHIC || buffer.data().graphicBlocks().size() != 1u) return false;
        const C2ConstGraphicBlock block = buffer.data().graphicBlocks()[0];
        const C2GraphicView view = block.map().get();
        if (view.error() != C2_OK) return false;
        const C2PlanarLayout& layout = view.layout();
        if (layout.type != C2PlanarLayout::TYPE_YUV || layout.numPlanes != 3) return false;
        const C2PlaneInfo& yp = layout.planes[C2PlanarLayout::PLANE_Y];
        const C2PlaneInfo& up = layout.planes[C2PlanarLayout::PLANE_U];
        const C2PlaneInfo& vp = layout.planes[C2PlanarLayout::PLANE_V];
        // 8-bit planar 4:2:0 (the software decoders' YV12 blocks).
        if (yp.allocatedDepth != 8 || yp.colInc != 1 || up.colInc != 1 || vp.colInc != 1 || up.colSampling != 2 || up.rowSampling != 2) return false;
        const C2Rect crop = view.crop();
        const uint8_t* y = view.data()[C2PlanarLayout::PLANE_Y] + static_cast<size_t>(crop.top) * yp.rowInc + crop.left;
        const uint8_t* u = view.data()[C2PlanarLayout::PLANE_U] + static_cast<size_t>(crop.top / 2) * up.rowInc + crop.left / 2;
        const uint8_t* v = view.data()[C2PlanarLayout::PLANE_V] + static_cast<size_t>(crop.top / 2) * vp.rowInc + crop.left / 2;
        int width = static_cast<int>(crop.width), height = static_cast<int>(crop.height);
        int outWidth = width, outHeight = height;
        if (!mProducer->size(&outWidth, &outHeight) || outWidth <= 0 || outHeight <= 0) { outWidth = width; outHeight = height; }
        int yStride = yp.rowInc, uStride = up.rowInc, vStride = vp.rowInc;
        if (outWidth != width || outHeight != height) {
            const int cw = (outWidth + 1) / 2, ch = (outHeight + 1) / 2;
            mScaled.resize(static_cast<size_t>(outWidth) * outHeight + 2 * static_cast<size_t>(cw) * ch);
            uint8_t* sy = mScaled.data();
            uint8_t* su = sy + static_cast<size_t>(outWidth) * outHeight;
            uint8_t* sv = su + static_cast<size_t>(cw) * ch;
            if (libyuv::I420Scale(y, yStride, u, uStride, v, vStride, width, height, sy, outWidth, su, cw, sv, cw, outWidth, outHeight,
                                  libyuv::kFilterBilinear) != 0) return false;
            y = sy; u = su; v = sv; yStride = outWidth; uStride = vStride = cw; width = outWidth; height = outHeight;
        }
        // The stream's colour aspects (the decoders attach them to each picture).
        C2Color::matrix_t matrix = C2Color::MATRIX_BT601;
        C2Color::range_t range = C2Color::RANGE_LIMITED;
        if (std::shared_ptr<const C2Info> info = buffer.getInfo(C2StreamColorAspectsInfo::output::PARAM_TYPE)) {
            const auto* aspects = static_cast<const C2StreamColorAspectsInfo::output*>(info.get());
            matrix = aspects->matrix;
            range = aspects->range;
        }
        const libyuv::YuvConstants* constants =
                matrix == C2Color::MATRIX_BT709 ? (range == C2Color::RANGE_FULL ? &libyuv::kYuvF709Constants : &libyuv::kYuvH709Constants) :
                matrix == C2Color::MATRIX_BT2020 ? (range == C2Color::RANGE_FULL ? &libyuv::kYuvV2020Constants : &libyuv::kYuv2020Constants) :
                (range == C2Color::RANGE_FULL ? &libyuv::kYuvJPEGConstants : &libyuv::kYuvI601Constants);
        mPixels.resize(static_cast<size_t>(width) * height);
        // libyuv's ARGB is B, G, R, A in memory: the compositor's BGRA.
        if (libyuv::I420ToARGBMatrix(y, yStride, u, uStride, v, vStride, reinterpret_cast<uint8_t*>(mPixels.data()), width * 4, constants,
                                     width, height) != 0) return false;
        return mProducer->post(mPixels.data(), width, height);
    }

    sp<HostSurfaceProducer> mProducer;
    std::string mCodec;
    std::mutex mLock;
    std::condition_variable mChanged;
    std::deque<Job> mQueue;
    bool mStop = false;
    std::thread mThread;
    std::vector<uint8_t> mScaled;
    std::vector<uint32_t> mPixels;
    struct Segment {
        uint64_t frames, late, dropped;
        int64_t firstPtsUs, lastPtsUs, minSkewUs, maxSkewUs;
    };
    std::vector<Segment> mSegments;
    std::atomic<int> mNotes{0};
};

struct MediaCodec::Host : public C2Component::Listener, public HostEncoder::Client, public std::enable_shared_from_this<MediaCodec::Host> {
    enum State { CREATED, CONFIGURED, STARTED, RELEASED };
    struct Output {
        sp<MediaCodecBuffer> buffer;
        int64_t timeUs = 0;
        uint32_t flags = 0;
        bool client = false;   // dequeued by the client, not yet released
        bool used = false;
        // Video (milestone 3): the decoded picture the buffer shows or
        // copies, kept until the client releases the buffer; with an output
        // Surface, the picture itself (rendered or dropped on release).
        std::shared_ptr<VideoOutput> picture;
        std::shared_ptr<C2Buffer> graphic;
        bool rendering = false;   // released by renderOutputBufferAndRelease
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
    std::deque<size_t> keptInputs;   // free, but the client has pictures enough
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
    // Video decoders (milestone 3).
    bool video = false;
    uint32_t width = 0, height = 0;
    int32_t clientColorFormat = COLOR_FormatYUV420Flexible;
    sp<ABuffer> imageData;   // the MediaImage2 of the last picture given to the client
    C2Rect crop;
    // The output Surface (video): its compositor queue and the renderer.
    sp<HostSurfaceProducer> surface;
    bool imageLogged = false;
    // What went through the codec (one line at release, for the media tests).
    struct Stats { uint64_t inputs = 0, inputEos = 0, outputs = 0, outputEos = 0, rendered = 0, released = 0;
                   int64_t blockMaxUs = 0, blockUs = 0, workMaxUs = 0; } stats;   // input blocks made; a work from queue to done
    std::map<uint64_t, std::chrono::steady_clock::time_point> queuedAt;
    std::shared_ptr<SurfaceRenderer> renderer;
    // An encoder (then there is no component). Its calls are made without the lock.
    std::unique_ptr<HostEncoder> encoder;

    // HostEncoder::Client.
    void onEncoderFormat(const sp<AMessage>& format, const std::vector<uint8_t>& config) override {
        std::vector<sp<AMessage>> notifications;
        {
            std::lock_guard<std::mutex> guard(lock);
            if (state != STARTED) return;
            outputFormat = format;
            if (callback) {
                sp<AMessage> message = callback->dup();
                message->setInt32("callbackID", CB_OUTPUT_FORMAT_CHANGED);
                message->setMessage("format", format);
                notifications.push_back(message);
            } else {
                ready.push_back({true, 0, format});
            }
            addOutput(config.data(), config.size(), 0, BUFFER_FLAG_CODECCONFIG, &notifications);
            changed.notify_all();
        }
        for (auto& message : notifications) message->post();
    }
    void onEncoderOutput(const uint8_t* data, size_t size, int64_t timeUs, uint32_t flags) override {
        std::vector<sp<AMessage>> notifications;
        {
            std::lock_guard<std::mutex> guard(lock);
            if (state != STARTED) return;
            addOutput(data, size, timeUs, flags, &notifications);
            changed.notify_all();
        }
        for (auto& message : notifications) message->post();
    }
    void onEncoderConsumed(int slot) override {
        std::vector<sp<AMessage>> notifications;
        {
            std::lock_guard<std::mutex> guard(lock);
            releaseInput(static_cast<size_t>(slot), &notifications);
            changed.notify_all();
        }
        for (auto& message : notifications) message->post();
    }
    void onEncoderError() override {
        sp<AMessage> notification;
        {
            std::lock_guard<std::mutex> guard(lock);
            stickyError = UNKNOWN_ERROR;
            notification = errorMessage(UNKNOWN_ERROR);
            changed.notify_all();
        }
        if (notification) notification->post();
    }
    bool encoderHasRoom() override {
        std::lock_guard<std::mutex> guard(lock);
        size_t used = 0;
        for (const Output& output : outputs) used += output.used ? 1 : 0;
        return used < 64;
    }
    // For the client's first buffers (under the lock).
    void giveInputs(std::vector<sp<AMessage>>* notifications) {
        if (encoder && encoder->hasInputSurface()) return;
        for (size_t i = 0; i < inputs.size(); ++i) releaseInput(i, notifications);
    }

    // C2Component::Listener (component threads).
    void onWorkDone_nb(std::weak_ptr<C2Component>, std::list<std::unique_ptr<C2Work>> works) override {
        std::vector<sp<AMessage>> notifications;
        {
            std::lock_guard<std::mutex> guard(lock);
            for (auto& work : works) {
                handleWork(*work, &notifications);
                giveKept(&notifications);
            }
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

    // Never while the client has no picture: a decoder may need 17 frames (16 to put in order) before its first one.
    bool picturesEnough() const {
        if (!video || encoder) return false;
        const auto out = static_cast<size_t>(std::count_if(outputs.begin(), outputs.end(), [](const Output& o) { return o.used; }));
        return out >= kMostPictures || (out && out + inFlight.size() >= kMostInVideo);
    }
    size_t depth() const { return video && !encoder ? kMostInVideo : kPipelineDepth; }
    // The buffers that stayed here, once there are fewer pictures, and those of works that wait in the component (it may
    // need more frames before it gives a picture, and has its own copy of the bytes).
    void giveKept(std::vector<sp<AMessage>>* notifications) {
        if (picturesEnough()) return;
        std::deque<size_t> kept;
        kept.swap(keptInputs);
        if (inFlight.size() < depth()) {
            for (auto& work : inFlight) {
                if (work.second < 0) continue;
                kept.push_back(static_cast<size_t>(work.second));
                work.second = -1;
            }
        }
        if (kept.empty()) return;
        for (size_t slot : kept) releaseInput(slot, notifications);
        changed.notify_all();
    }
    void releaseInput(size_t slot, std::vector<sp<AMessage>>* notifications) {
        if (state != STARTED) return;
        if (picturesEnough()) {
            keptInputs.push_back(slot);
            return;
        }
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
        if (video) {
            // CCodecConfig's raw video port keys, with what CCodecBuffers'
            // handleImageData adds from the picture's MediaImage2: image-data,
            // stride, slice-height, and the picture's own width and height.
            format->setString(KEY_MIME, MIMETYPE_VIDEO_RAW);
            format->setInt32(KEY_COLOR_FORMAT, clientColorFormat);
            if (width && height) {
                format->setInt32(KEY_WIDTH, static_cast<int32_t>(width));
                format->setInt32(KEY_HEIGHT, static_cast<int32_t>(height));
            }
            if (crop.width && crop.height) {
                format->setRect("crop", static_cast<int32_t>(crop.left), static_cast<int32_t>(crop.top),
                                static_cast<int32_t>(crop.left + crop.width - 1), static_cast<int32_t>(crop.top + crop.height - 1));
            } else if (width && height) {
                format->setRect("crop", 0, 0, static_cast<int32_t>(width) - 1, static_cast<int32_t>(height) - 1);
            }
            if (imageData != nullptr) {
                format->setBuffer("image-data", imageData);
                const MediaImage2* image = reinterpret_cast<const MediaImage2*>(imageData->data());
                if (image->mNumPlanes > 0 && image->mType != MediaImage2::MEDIA_IMAGE_TYPE_UNKNOWN) {
                    const int32_t stride = static_cast<int32_t>(image->mPlane[0].mRowInc);
                    format->setInt32(KEY_STRIDE, stride);
                    format->setInt32(KEY_WIDTH, static_cast<int32_t>(image->mWidth));
                    format->setInt32(KEY_HEIGHT, static_cast<int32_t>(image->mHeight));
                    if (image->mNumPlanes > 1 && stride > 0) {
                        const int64_t delta = static_cast<int64_t>(image->mPlane[1].mOffset) - image->mPlane[0].mOffset;
                        format->setInt32(KEY_SLICE_HEIGHT, static_cast<int32_t>(delta / stride));
                    }
                }
            }
            return format;
        }
        format->setString(KEY_MIME, MIMETYPE_AUDIO_RAW);
        if (sampleRate) format->setInt32(KEY_SAMPLE_RATE, static_cast<int32_t>(sampleRate));
        if (channelCount) format->setInt32(KEY_CHANNEL_COUNT, static_cast<int32_t>(channelCount));
        format->setInt32(KEY_PCM_ENCODING, pcmEncoding);
        return format;
    }

    void queryOutputParameters() {
        if (video) {
            C2StreamPictureSizeInfo::output size(0u, 0u, 0u);
            std::vector<std::unique_ptr<C2Param>> heap;
            component->intf()->query_vb({&size}, {}, C2_MAY_BLOCK, &heap);
            if (size) { width = size.width; height = size.height; }
            return;
        }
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

    // An output buffer for the client: a copy of PCM (audio), or a decoded
    // picture (video), which the client buffer shows (or holds a copy of) as
    // CCodec's RawGraphicOutputBuffers give it.
    void addOutput(const uint8_t* data, size_t size, int64_t timeUs, uint32_t flags, std::vector<sp<AMessage>>* notifications,
                   std::shared_ptr<VideoOutput> picture = nullptr, std::shared_ptr<C2Buffer> graphic = nullptr) {
        const size_t index = outputSlot();
        Output& output = outputs[index];
        size_t offset = 0;
        output.graphic = std::move(graphic);
        if (output.graphic) {
            output.buffer = new MediaCodecBuffer(outputFormat, new ABuffer(nullptr, 1));
            size = 1;
        } else if (picture) {
            output.buffer = new MediaCodecBuffer(outputFormat, picture->data);
            const MediaImage2* image = reinterpret_cast<const MediaImage2*>(picture->imageData->data());
            // CCodecBuffers::handleImageData: the range starts at the first plane.
            offset = image->mNumPlanes > 1 ? image->mPlane[0].mOffset : 0;
            size = picture->data->size() - offset;
            // Its image-data and crop-rect (MediaCodec::dequeuePortBuffer: the
            // format's crop as the buffer's crop-rect) are set below.
        } else {
            if (!output.buffer || output.buffer->capacity() < size || output.picture || !output.buffer->base()) {
                output.buffer = new MediaCodecBuffer(outputFormat, new ABuffer(std::max<size_t>(size, 1)));
            }
            if (size) std::memcpy(output.buffer->base(), data, size);
        }
        output.picture = std::move(picture);
        output.buffer->setRange(offset, size);
        // MediaCodecBuffer::setFormat clears the buffer's meta: the format
        // first, then the picture's image-data and crop-rect and the time.
        output.buffer->setFormat(outputFormat);
        if (output.picture) {
            const VideoOutput& p = *output.picture;
            output.buffer->meta()->setBuffer("image-data", p.imageData);
            output.buffer->meta()->setRect("crop-rect", static_cast<int32_t>(p.crop.left), static_cast<int32_t>(p.crop.top),
                                           static_cast<int32_t>(p.crop.left + p.crop.width - 1),
                                           static_cast<int32_t>(p.crop.top + p.crop.height - 1));
        }
        output.buffer->meta()->setInt64("timeUs", timeUs);
        ++stats.outputs;
        if (flags & BUFFER_FLAG_EOS) ++stats.outputEos;
        output.timeUs = timeUs;
        output.flags = flags;
        output.used = true;
        output.client = false;
        if (callback) {
            output.client = true;
            sp<AMessage> message = callback->dup();
            message->setInt32("callbackID", CB_OUTPUT_AVAILABLE);
            message->setInt32("index", static_cast<int32_t>(index));
            message->setSize("offset", offset);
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
            for (const char* key : {KEY_SAMPLE_RATE, KEY_CHANNEL_COUNT, KEY_PCM_ENCODING, KEY_WIDTH, KEY_HEIGHT, KEY_STRIDE,
                                    KEY_SLICE_HEIGHT, KEY_COLOR_FORMAT}) {
                const bool x = format->findInt32(key, &a), y = outputFormat->findInt32(key, &b);
                same = same && x == y && a == b;
            }
            int32_t l1 = 0, t1 = 0, r1 = 0, b1 = 0, l2 = 0, t2 = 0, r2 = 0, b2 = 0;
            const bool x = format->findRect("crop", &l1, &t1, &r1, &b1), y = outputFormat->findRect("crop", &l2, &t2, &r2, &b2);
            same = same && x == y && l1 == l2 && t1 == t2 && r1 == r2 && b1 == b2;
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
        if (auto queued = queuedAt.find(index); queued != queuedAt.end()) {
            stats.workMaxUs = std::max(stats.workMaxUs, elapsed(queued->second));
            queuedAt.erase(queued);
        }
        auto found = inFlight.find(index);
        if (found != inFlight.end()) {
            if (found->second >= 0) keptInputs.push_back(static_cast<size_t>(found->second));   // given by giveKept, once this work's picture counts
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
                else if (update->index() == C2StreamPictureSizeInfo::output::PARAM_TYPE) {
                    width = static_cast<C2StreamPictureSizeInfo::output*>(update.get())->width;
                    height = static_cast<C2StreamPictureSizeInfo::output*>(update.get())->height;
                }
            }
            const bool eos = worklet->output.flags & C2FrameData::FLAG_END_OF_STREAM;
            const int64_t timeUs = static_cast<int64_t>(worklet->output.ordinal.timestamp.peekull());
            bool produced = false;
            for (auto& buffer : worklet->output.buffers) {
                if (!buffer) continue;
                if (buffer->data().type() == C2BufferData::GRAPHIC && surface != nullptr) {
                    // With an output Surface the client gets no bytes (its
                    // ByteBuffer is null), only the index to render or drop:
                    // CCodec's DummyContainerBuffer, of size 1.
                    crop = buffer->data().graphicBlocks()[0].crop();
                    announceFormat(notifications);
                    addOutput(nullptr, 0, timeUs, eos ? BUFFER_FLAG_EOS : 0, notifications, nullptr, buffer);
                    produced = true;
                    continue;
                }
                if (buffer->data().type() == C2BufferData::GRAPHIC) {
                    auto picture = std::make_shared<VideoOutput>();
                    sp<AMessage> client = new AMessage;
                    client->setInt32(KEY_COLOR_FORMAT, clientColorFormat);
                    const status_t err = WrapGraphicOutput(buffer, client, picture.get());
                    if (err != OK) {
                        ALOGE("component %s: picture not convertible to the client's format (%d)", name.c_str(), err);
                        continue;
                    }
                    imageData = picture->imageData;
                    crop = picture->crop;
                    announceFormat(notifications);
                    addOutput(nullptr, 0, timeUs, eos ? BUFFER_FLAG_EOS : 0, notifications, std::move(picture));
                    produced = true;
                    continue;
                }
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

    // Input slots and the component's queue. The client's bytes are copied
    // into a block of the component's own (below), so a slot is free as soon
    // as its work is queued, as CCodec frees an input buffer once the
    // component let go of it (SimpleC2Component drops a work's input when it
    // keeps the work pending: a video decoder holds several works until it
    // can output in display order, more than there are slots here). The slot
    // goes back at once while fewer than kPipelineDepth works are in the
    // component (kMostInVideo for a video decoder, whose queue turns into
    // pictures), else when enough other works are done (giveKept), which
    // bounds the queue.
    static constexpr size_t kPipelineDepth = 32;
    status_t queueWork(ssize_t slot, const uint8_t* data, size_t size, int64_t timeUs, uint32_t flags,
                       std::vector<sp<AMessage>>* notifications = nullptr) {
        auto work = std::make_unique<C2Work>();
        uint32_t c2flags = 0;
        if (flags & BUFFER_FLAG_EOS) c2flags |= C2FrameData::FLAG_END_OF_STREAM;
        if (flags & BUFFER_FLAG_CODECCONFIG) c2flags |= C2FrameData::FLAG_CODEC_CONFIG;
        if (flags & BUFFER_FLAG_DECODE_ONLY) c2flags |= C2FrameData::FLAG_DROP_FRAME;
        work->input.flags = static_cast<C2FrameData::flags_t>(c2flags);
        work->input.ordinal.timestamp = static_cast<uint64_t>(timeUs);
        work->input.ordinal.frameIndex = frameIndex;
        work->input.ordinal.customOrdinal = static_cast<uint64_t>(timeUs);
        const auto begun = std::chrono::steady_clock::now();
        if (size) {
            std::shared_ptr<C2LinearBlock> block;
            c2_status_t err = pool->fetchLinearBlock(static_cast<uint32_t>(size), {C2MemoryUsage::CPU_READ, C2MemoryUsage::CPU_WRITE}, &block);
            if (err != C2_OK || !block) return NO_MEMORY;
            C2WriteView view = block->map().get();
            if (view.error() != C2_OK) return NO_MEMORY;
            std::memcpy(view.data(), data, size);
            work->input.buffers.push_back(C2Buffer::CreateLinearBuffer(block->share(0, static_cast<uint32_t>(size), C2Fence())));
        }
        const int64_t blockUs = elapsed(begun);
        stats.blockUs += blockUs;
        stats.blockMaxUs = std::max(stats.blockMaxUs, blockUs);
        work->worklets.emplace_back(new C2Worklet);
        inFlight[frameIndex] = slot;
        queuedAt[frameIndex] = std::chrono::steady_clock::now();
        ++frameIndex;
        std::list<std::unique_ptr<C2Work>> items;
        items.push_back(std::move(work));
        const c2_status_t err = component->queue_nb(&items);
        if (err != C2_OK) {
            inFlight.erase(frameIndex - 1);
            queuedAt.erase(frameIndex - 1);
            return err == C2_BAD_STATE ? INVALID_OPERATION : UNKNOWN_ERROR;
        }
        if (flags & BUFFER_FLAG_EOS) inputEnded = true;
        ++stats.inputs;
        if (flags & BUFFER_FLAG_EOS) ++stats.inputEos;
        if (slot >= 0 && notifications && inFlight.size() <= depth()) {
            inFlight[frameIndex - 1] = -1;
            releaseInput(static_cast<size_t>(slot), notifications);
        }
        return OK;
    }
};

MediaCodec::MediaCodec() : mHost(nullptr) {}

MediaCodec::~MediaCodec() {
    if (mHost && mHost->component && mHost->state != Host::RELEASED) {
        mHost->component->release();
    }
    if (mHost && mHost->encoder) mHost->encoder->release();
}

void MediaCodec::onMessageReceived(const sp<AMessage>&) {}

sp<MediaCodec> MediaCodec::CreateByComponentName(const sp<ALooper>&, const AString& name, status_t* err, pid_t, uid_t) {
    status_t status = NAME_NOT_FOUND;
    sp<MediaCodec> codec;
    if (std::unique_ptr<HostEncoder> encoder = CreateHostEncoder(name.c_str())) {
        codec = new MediaCodec();
        codec->mHost = std::make_unique<Host>();
        for (const HostEncoderInfo& info : HostEncoders()) {
            if (name != info.name && name != info.alias) continue;
            codec->mHost->name = info.name;
            codec->mHost->mediaType = info.mediaType;
            codec->mHost->video = info.video;
        }
        codec->mHost->encoder = std::move(encoder);
        if (err) *err = OK;
        return codec;
    }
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
    if (encoder) {
        for (const HostEncoderInfo& info : HostEncoders()) {
            if (strcasecmp(info.mediaType, mime.c_str())) continue;
            if (sp<MediaCodec> codec = CreateByComponentName(looper, AString(info.name), err, pid, uid)) return codec;
        }
    }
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

sp<PersistentSurface> MediaCodec::CreatePersistentInputSurface() {
    sp<IGraphicBufferProducer> input = CreatePersistentEncoderInput();
    return input != nullptr ? sp<PersistentSurface>(new PersistentSurface(input)) : nullptr;
}

status_t MediaCodec::getGloballyAvailableResources(std::vector<GlobalResourceInfo>&) { return INVALID_OPERATION; }

status_t MediaCodec::configure(const sp<AMessage>& format, const sp<Surface>& nativeWindow, const sp<ICrypto>& crypto, uint32_t flags) {
    return configure(format, nativeWindow, crypto, nullptr, flags);
}

status_t MediaCodec::configure(const sp<AMessage>& format, const sp<Surface>& nativeWindow, const sp<ICrypto>& crypto,
                               const sp<IDescrambler>& descrambler, uint32_t flags) {
    if (!mHost) return NO_INIT;
    Host& host = *mHost;
    std::lock_guard<std::mutex> guard(host.lock);
    if (host.state != Host::CREATED) return INVALID_OPERATION;
    if (crypto || descrambler) return ERROR_UNSUPPORTED;           // no DRM or CAS HAL
    if (flags & CONFIGURE_FLAG_USE_BLOCK_MODEL) return ERROR_UNSUPPORTED;
    if (!format) return BAD_VALUE;
    if (host.encoder) {
        if (!(flags & CONFIGURE_FLAG_ENCODE) || nativeWindow != nullptr) return BAD_VALUE;
        HostEncoder::Setup setup;
        const status_t result = host.encoder->configure(format, &setup);  // it has no client yet: no call comes back
        if (result != OK) return result;
        host.inputFormat = setup.inputFormat;
        host.outputFormat = setup.outputFormat;
        host.pendingFormat.clear();
        host.inputs.clear();
        host.inputWithClient.assign(kInputSlots, false);
        for (size_t i = 0; i < kInputSlots; ++i) {
            sp<MediaCodecBuffer> buffer = new MediaCodecBuffer(host.inputFormat, new ABuffer(setup.inputSize));
            if (setup.image != nullptr) buffer->meta()->setBuffer("image-data", setup.image);
            host.inputs.push_back(buffer);
        }
        host.state = Host::CONFIGURED;
        return OK;
    }
    if (flags & CONFIGURE_FLAG_ENCODE) return ERROR_UNSUPPORTED;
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
    // Video decoders (milestone 3): the coded picture size (KEY_WIDTH,
    // KEY_HEIGHT), and the colour format the client asks for its byte
    // buffers (KEY_COLOR_FORMAT; flexible YUV 4:2:0 by default, as CCodec).
    host.video = !strncasecmp(host.mediaType.c_str(), "video/", 6);
    int32_t width = 0, height = 0;
    if (host.video && format->findInt32(KEY_WIDTH, &width) && format->findInt32(KEY_HEIGHT, &height) && width > 0 && height > 0) {
        params.emplace_back(new C2StreamPictureSizeInfo::input(0u, static_cast<uint32_t>(width), static_cast<uint32_t>(height)));
    }
    host.clientColorFormat = COLOR_FormatYUV420Flexible;
    if (host.video && format->findInt32(KEY_COLOR_FORMAT, &value)) host.clientColorFormat = value;
    host.imageData.clear();
    host.crop = C2Rect();
    // An output Surface (video decoders): pictures go to its compositor queue.
    host.renderer.reset();
    host.surface = host.video ? HostProducerOf(nativeWindow) : nullptr;
    if (host.video) {
        std::fprintf(stderr, "ANDRODOS_MEDIA_CODEC_CONFIGURE codec=%s surface=%d host_queue=%d\n", host.name.c_str(),
                     nativeWindow != nullptr ? 1 : 0, host.surface != nullptr ? 1 : 0);
        std::fflush(stderr);
    }
    if (nativeWindow != nullptr && host.surface == nullptr) return ERROR_UNSUPPORTED;
    if (host.surface != nullptr) host.renderer = std::make_shared<SurfaceRenderer>(host.surface, host.name.c_str());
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
// An encoder's pictures from a Surface, between configure and start.
status_t MediaCodec::createInputSurface(sp<IGraphicBufferProducer>* producer) {
    if (!mHost) return NO_INIT;
    if (!mHost->encoder) return INVALID_OPERATION;
    std::lock_guard<std::mutex> guard(mHost->lock);
    return mHost->state == Host::CONFIGURED ? mHost->encoder->createInputSurface(producer) : static_cast<status_t>(INVALID_OPERATION);
}
status_t MediaCodec::setInputSurface(const sp<PersistentSurface>& surface) {
    if (!mHost) return NO_INIT;
    if (!mHost->encoder) return INVALID_OPERATION;
    if (surface == nullptr) return BAD_VALUE;
    std::lock_guard<std::mutex> guard(mHost->lock);
    return mHost->state == Host::CONFIGURED ? mHost->encoder->setInputSurface(surface->getBufferProducer()) : static_cast<status_t>(INVALID_OPERATION);
}

status_t MediaCodec::start() {
    if (!mHost) return NO_INIT;
    Host& host = *mHost;
    std::vector<sp<AMessage>> notifications;
    {
        std::lock_guard<std::mutex> guard(host.lock);
        if (host.state == Host::STARTED && host.resumePending) {
            host.resumePending = false;
            host.giveInputs(&notifications);
            goto post;
        }
        if (host.state != Host::CONFIGURED) return INVALID_OPERATION;
        if (host.encoder) {
            const status_t started = host.encoder->start(&host);  // its thread's first call waits for the lock
            if (started != OK) return started;
        } else if (host.component->start() != C2_OK) return UNKNOWN_ERROR;
        host.state = Host::STARTED;
        host.stickyError = OK;
        host.inputEnded = false;
        host.formatAnnounced = false;
        host.ready.clear();
        for (auto& output : host.outputs) output = Host::Output();
        host.freeInputs.clear();
        host.keptInputs.clear();
        // The codec-specific data of the format, ahead of any client input.
        for (const sp<ABuffer>& buffer : host.csd) {
            status_t err = host.queueWork(-1, buffer->data(), buffer->size(), 0, BUFFER_FLAG_CODECCONFIG);
            if (err != OK) return err;
        }
        host.giveInputs(&notifications);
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
    if (host.encoder) host.encoder->stop();
    else if (started) host.component->stop();
    guard.lock();
    host.inFlight.clear();
    host.queuedAt.clear();
    host.ready.clear();
    host.freeInputs.clear();
    host.keptInputs.clear();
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
    if (host.encoder) {
        host.encoder->release();
    } else {
        if (started) host.component->stop();
        host.component->release();
    }
    host.renderer.reset();   // renders what was queued, then reports
    guard.lock();
    std::fprintf(stderr, "ANDRODOS_MEDIA_CODEC_STATS codec=%s inputs=%llu input_eos=%llu outputs=%llu output_eos=%llu rendered=%llu released=%llu "
                 "block_us=%lld block_max_us=%lld work_max_us=%lld\n",
                 host.name.c_str(), (unsigned long long)host.stats.inputs, (unsigned long long)host.stats.inputEos,
                 (unsigned long long)host.stats.outputs, (unsigned long long)host.stats.outputEos, (unsigned long long)host.stats.rendered,
                 (unsigned long long)host.stats.released, (long long)host.stats.blockUs, (long long)host.stats.blockMaxUs,
                 (long long)host.stats.workMaxUs);
    std::fflush(stderr);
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
    if (host.encoder) host.encoder->flush();
    else host.component->flush_sm(C2Component::FLUSH_COMPONENT, &flushed);
    guard.lock();
    host.inFlight.clear();
    host.queuedAt.clear();
    host.ready.clear();
    for (auto& output : host.outputs) output = Host::Output();
    host.freeInputs.clear();
    host.keptInputs.clear();
    host.inputEnded = false;
    host.formatAnnounced = true;   // the format stays; MediaCodec does not announce it again after a flush
    std::fill(host.inputWithClient.begin(), host.inputWithClient.end(), false);
    if (!host.callback) {
        for (size_t i = 0; i < host.inputs.size() && !(host.encoder && host.encoder->hasInputSurface()); ++i) host.freeInputs.push_back(i);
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
    std::vector<sp<AMessage>> notifications;
    std::unique_lock<std::mutex> guard(host.lock);
    if (host.state != Host::STARTED) return INVALID_OPERATION;
    if (host.stickyError != OK) return host.stickyError;
    if (index >= host.inputs.size() || !host.inputWithClient[index]) {
        if (errorDetailMsg) *errorDetailMsg = "invalid input buffer index";
        return BAD_INDEX;
    }
    const sp<MediaCodecBuffer>& buffer = host.inputs[index];
    if (offset > buffer->capacity() || size > buffer->capacity() - offset) return BAD_VALUE;
    if (host.inputEnded) {
        // CCodecBufferChannel::queueInputBufferInternal: "buffers after EOS
        // ignored" (accepted, not queued; a flush gives them back). NuPlayer's
        // decoder queues an end of stream on every input buffer it holds.
        host.inputWithClient[index] = false;
        return OK;
    }
    host.inputWithClient[index] = false;
    if (host.encoder) {
        ++host.stats.inputs;
        if (flags & BUFFER_FLAG_EOS) {
            host.inputEnded = true;
            ++host.stats.inputEos;
        }
        const sp<MediaCodecBuffer> kept = buffer;
        guard.unlock();
        const status_t queued = host.encoder->queue(static_cast<int>(index), kept->base() + offset, size, presentationTimeUs, flags);
        if (queued != OK && errorDetailMsg) *errorDetailMsg = "the encoder refused the input";
        return queued;
    }
    status_t err = host.queueWork(static_cast<ssize_t>(index), buffer->base() + offset, size, presentationTimeUs, flags, &notifications);
    if (err != OK) {
        host.inputWithClient[index] = true;
        if (errorDetailMsg) *errorDetailMsg = "the component refused the input";
    }
    host.changed.notify_all();
    guard.unlock();
    for (auto& message : notifications) message->post();
    return err;
}

status_t MediaCodec::queueInputBuffers(size_t index, size_t offset, size_t size, const sp<BufferInfosWrapper>& infos, AString* error) {
    // Large audio frames: several access units in one buffer, each queued as
    // its own work here (the components of this milestone take one each).
    if (!infos || infos->value.empty()) return BAD_VALUE;
    if (mHost && mHost->encoder) {  // sound that follows: one buffer of it, at the first one's time
        return queueInputBuffer(index, offset, size, infos->value.front().mTimestamp, infos->value.back().mFlags, error);
    }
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

// Milestone 3: a picture to the output Surface, presented no earlier than
// timestampNs (CLOCK_MONOTONIC; 0: at once), as BufferQueue's desired present
// time. Without a Surface the buffer is released, as on Android.
status_t MediaCodec::renderOutputBufferAndRelease(size_t index, int64_t timestampNs) {
    if (!mHost) return NO_INIT;
    Host& host = *mHost;
    std::shared_ptr<C2Buffer> graphic;
    std::shared_ptr<SurfaceRenderer> renderer;
    int64_t timeUs = 0;
    {
        std::lock_guard<std::mutex> guard(host.lock);
        if (host.state != Host::STARTED) return INVALID_OPERATION;
        if (index >= host.outputs.size() || !host.outputs[index].used || !host.outputs[index].client) return BAD_INDEX;
        graphic = host.outputs[index].graphic;
        timeUs = host.outputs[index].timeUs;
        renderer = host.renderer;
        host.outputs[index].rendering = true;
        ++host.stats.rendered;
    }
    if (graphic && renderer) renderer->render(graphic, timeUs, timestampNs);
    return releaseOutputBuffer(index);
}
status_t MediaCodec::renderOutputBufferAndRelease(size_t index) { return renderOutputBufferAndRelease(index, 0); }

status_t MediaCodec::releaseOutputBuffer(size_t index) {
    if (!mHost) return NO_INIT;
    Host& host = *mHost;
    std::vector<sp<AMessage>> notifications;
    std::unique_lock<std::mutex> guard(host.lock);
    if (host.state != Host::STARTED) return INVALID_OPERATION;
    if (index >= host.outputs.size() || !host.outputs[index].used || !host.outputs[index].client) return BAD_INDEX;
    // A picture given back without rendering it (dropped).
    if (host.outputs[index].graphic && host.renderer && !host.outputs[index].rendering) {
        host.renderer->note(host.outputs[index].timeUs, false, 0);
    }
    host.outputs[index].rendering = false;
    host.outputs[index].used = false;
    ++host.stats.released;   // every buffer the client gave back, rendered or not
    host.outputs[index].picture.reset();   // the decoded picture returns to its pool
    host.outputs[index].graphic.reset();
    host.outputs[index].client = false;
    host.giveKept(&notifications);
    guard.unlock();
    for (auto& message : notifications) message->post();
    return OK;
}

// Only with an input surface.
status_t MediaCodec::signalEndOfInputStream() {
    if (!mHost || !mHost->encoder) return INVALID_OPERATION;
    {
        std::lock_guard<std::mutex> guard(mHost->lock);
        if (mHost->state != Host::STARTED) return INVALID_OPERATION;
        if (mHost->encoder->hasInputSurface()) ++mHost->stats.inputEos;
    }
    return mHost->encoder->signalEndOfInputStream();
}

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
    // The first picture a byte-buffer client reads: what Image and
    // ByteBuffer are made of (the media tests record it).
    sp<ABuffer> image;
    if (mHost->video && !mHost->imageLogged && *buffer != nullptr && (*buffer)->size() > 0) {
        mHost->imageLogged = true;
        const bool hasImage = (*buffer)->meta()->findBuffer("image-data", &image) && image != nullptr;
        std::fprintf(stderr, "ANDRODOS_MEDIA_CODEC_IMAGE codec=%s base=%d offset=%zu size=%zu capacity=%zu image_data=%zu",
                     mHost->name.c_str(), (*buffer)->base() != nullptr ? 1 : 0, (*buffer)->offset(), (*buffer)->size(),
                     (*buffer)->capacity(), hasImage ? image->size() : 0);
        if (hasImage && image->size() >= sizeof(MediaImage2)) {
            const auto* m = reinterpret_cast<const MediaImage2*>(image->data());
            std::fprintf(stderr, " type=%d planes=%u size=%ux%u depth=%u/%u", m->mType, m->mNumPlanes, m->mWidth, m->mHeight, m->mBitDepth,
                         m->mBitDepthAllocated);
            for (uint32_t i = 0; i < m->mNumPlanes && i < MediaImage2::MAX_NUM_PLANES; ++i) {
                std::fprintf(stderr, " p%u=%u/%d/%d/%u/%u", i, m->mPlane[i].mOffset, m->mPlane[i].mColInc, m->mPlane[i].mRowInc,
                             m->mPlane[i].mHorizSubsampling, m->mPlane[i].mVertSubsampling);
            }
        }
        std::fprintf(stderr, "\n");
        std::fflush(stderr);
    }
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

// Milestone 3: MediaCodec.setOutputSurface, to another compositor queue.
status_t MediaCodec::setSurface(const sp<Surface>& surface) {
    if (!mHost) return NO_INIT;
    Host& host = *mHost;
    sp<HostSurfaceProducer> producer = HostProducerOf(surface);
    if (!host.video || host.surface == nullptr || producer == nullptr) return ERROR_UNSUPPORTED;
    std::shared_ptr<SurfaceRenderer> previous;
    {
        std::lock_guard<std::mutex> guard(host.lock);
        previous = std::move(host.renderer);
        host.surface = producer;
        host.renderer = std::make_shared<SurfaceRenderer>(producer, host.name.c_str());
    }
    return OK;
}
status_t MediaCodec::detachOutputSurface() { return ERROR_UNSUPPORTED; }
status_t MediaCodec::requestIDRFrame() {
    if (!mHost || !mHost->encoder) return ERROR_UNSUPPORTED;
    sp<AMessage> parameters = new AMessage;
    parameters->setInt32(PARAMETER_KEY_REQUEST_SYNC_FRAME, 0);
    return mHost->encoder->setParameters(parameters);
}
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
        item->setCString("android.media.mediacodec.mode", mHost->video ? "video" : "audio");
        if (mHost->video && mHost->width) item->setInt32("android.media.mediacodec.width", static_cast<int32_t>(mHost->width));
        if (mHost->video && mHost->height) item->setInt32("android.media.mediacodec.height", static_cast<int32_t>(mHost->height));
        item->setInt32("android.media.mediacodec.encoder", mHost->encoder ? 1 : 0);
        item->setInt32("android.media.mediacodec.secure", 0);
        if (mHost->sampleRate) item->setInt32("android.media.mediacodec.sampleRate", static_cast<int32_t>(mHost->sampleRate));
        if (mHost->channelCount) item->setInt32("android.media.mediacodec.channelCount", static_cast<int32_t>(mHost->channelCount));
    }
    delete mediametrics::Item::convert(reply);
    reply = mediametrics::Item::convert(item);
    return OK;
}

status_t MediaCodec::setParameters(const sp<AMessage>& parameters) {
    if (mHost && mHost->encoder && parameters != nullptr) {
        {
            std::lock_guard<std::mutex> guard(mHost->lock);
            if (mHost->state != Host::STARTED && mHost->state != Host::CONFIGURED) return INVALID_OPERATION;
        }
        return mHost->encoder->setParameters(parameters);
    }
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
