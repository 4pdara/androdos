// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// media-codec-reference (Linux, scripts/media-codec-build.py --target linux):
// decodes each file through the original extractors (NuMediaExtractor, the
// extractor plugins) and the original Codec2 software decoders of the
// platform component store, and prints the SHA-256 of the decoded PCM, and
// for video (milestone 3) of the pictures as a byte-buffer client receives
// them and as compact YUV planes. This is
// the bit-exactness reference for the Windows product runs, built from the
// same sources with the host compiler. The codec is driven directly through
// the Codec2 API, as CCodec drives it: codec-specific data first as
// codec-config work, then one work per access unit, then end of stream.
#include <utils/RefBase.h>
#include <media/MediaHTTPService.h>
#include <media/stagefright/NuMediaExtractor.h>
#include <media/stagefright/foundation/ABuffer.h>
#include <media/stagefright/foundation/AMessage.h>
#include <media/stagefright/foundation/AString.h>
#include <C2Buffer.h>
#include <C2Component.h>
#include <C2Config.h>
#include <C2PlatformSupport.h>
#include <C2Work.h>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <list>
#include <map>
#include <mutex>
#include <string>
#include <vector>
#include "sha256.h"
#include "video_output.h"
#include "player/recorder_writer.h"
#include "../../../../engine/src/microphone_protocol.h"
#include <cmath>
#include <fcntl.h>
#include <unistd.h>
#include <media/stagefright/MediaMuxer.h>
#include <media/stagefright/MediaSource.h>
#include <media/stagefright/MetaData.h>
#ifdef ANDRODOS_REFERENCE_PLAYER
#include <media/mediaplayer.h>
#include <media/AudioSystem.h>
#include <media/MediaPlayerInterface.h>
#include "player/host_audio_sink.h"
#include <media/IMediaRecorder.h>
#include <atomic>
#include <time.h>
#include "host_surface.h"
#include <media/stagefright/MediaCodec.h>
#include <media/MediaCodecBuffer.h>
#include <mediadrm/ICrypto.h>
#endif

#ifdef _WIN32
#include <windows.h>
#endif

extern "C" void AndroDosMediaHostInit();

using namespace android;

namespace {
struct Listener : public C2Component::Listener {
    std::mutex lock;
    std::condition_variable changed;
    std::list<std::unique_ptr<C2Work>> done;
    void onWorkDone_nb(std::weak_ptr<C2Component>, std::list<std::unique_ptr<C2Work>> works) override {
        std::lock_guard<std::mutex> guard(lock);
        for (auto& work : works) done.push_back(std::move(work));
        changed.notify_all();
    }
    void onTripped_nb(std::weak_ptr<C2Component>, std::vector<std::shared_ptr<C2SettingResult>>) override {}
    void onError_nb(std::weak_ptr<C2Component>, uint32_t code) override {
        std::fprintf(stderr, "component error %u\n", code);
    }
};

std::string decoder_for(const char* mime) {
    std::shared_ptr<C2ComponentStore> store = GetCodec2PlatformComponentStore();
    for (const auto& traits : store->listComponents()) {
        if (traits->kind == C2Component::KIND_DECODER && traits->mediaType == mime) return traits->name;
    }
    return {};
}

// Decodes the first track of |kind| ("audio/" or "video/") of |path| and
// prints one line under |label|. Audio: the PCM's size and SHA-256. Video
// (milestone 3): the pictures in the order the component returns them, as a
// byte-buffer client gets them (video_output.h): the client buffers' bytes,
// and the pictures as compact YUV 4:2:0 planes (what Image.getPlanes() reads
// and what FFmpeg's yuv420p decode gives), and the presentation times.
int decode(const char* path, const char* kind, const std::string& label, const char* dump) {
    sp<NuMediaExtractor> extractor = new NuMediaExtractor(NuMediaExtractor::EntryPoint::OTHER);
    status_t err = extractor->setDataSource(nullptr, path);
    if (err != OK) { std::printf("%s error=setDataSource:%d\n", label.c_str(), err); return 1; }
    size_t track = SIZE_MAX;
    sp<AMessage> format;
    AString mime;
    for (size_t i = 0; i < extractor->countTracks(); ++i) {
        sp<AMessage> f;
        if (extractor->getTrackFormat(i, &f) == OK && f->findString("mime", &mime) && !strncmp(mime.c_str(), kind, 6)) {
            track = i; format = f; break;
        }
    }
    if (track == SIZE_MAX) { std::printf("%s error=no-track\n", label.c_str()); return 1; }
    const bool video = !std::strcmp(kind, "video/");
    extractor->selectTrack(track);
    const std::string name = decoder_for(mime.c_str());
    if (name.empty()) { std::printf("%s error=no-decoder mime=%s\n", label.c_str(), mime.c_str()); return 1; }
    std::shared_ptr<C2ComponentStore> store = GetCodec2PlatformComponentStore();
    std::shared_ptr<C2Component> component;
    if (store->createComponent(name, &component) != C2_OK) { std::printf("%s error=create\n", label.c_str()); return 1; }
    auto listener = std::make_shared<Listener>();
    component->setListener_vb(listener, C2_MAY_BLOCK);
    int32_t width = 0, height = 0;
    if (video && format->findInt32("width", &width) && format->findInt32("height", &height)) {
        // The picture size CCodecConfig gives a decoder from the track format.
        C2StreamPictureSizeInfo::input size(0u, static_cast<uint32_t>(width), static_cast<uint32_t>(height));
        std::vector<std::unique_ptr<C2SettingResult>> failures;
        component->intf()->config_vb({&size}, C2_MAY_BLOCK, &failures);
    }
    std::shared_ptr<C2BlockPool> pool;
    GetCodec2BlockPool(C2BlockPool::BASIC_LINEAR, nullptr, &pool);
    if (component->start() != C2_OK) { std::printf("%s error=start\n", label.c_str()); return 1; }
    uint64_t index = 0;
    auto queue = [&](const uint8_t* data, size_t size, int64_t timeUs, uint32_t flags) {
        auto work = std::make_unique<C2Work>();
        work->input.flags = static_cast<C2FrameData::flags_t>(flags);
        work->input.ordinal.timestamp = static_cast<uint64_t>(timeUs);
        work->input.ordinal.frameIndex = index++;
        work->input.ordinal.customOrdinal = static_cast<uint64_t>(timeUs);
        if (size) {
            std::shared_ptr<C2LinearBlock> block;
            pool->fetchLinearBlock(static_cast<uint32_t>(size), {C2MemoryUsage::CPU_READ, C2MemoryUsage::CPU_WRITE}, &block);
            C2WriteView view = block->map().get();
            std::memcpy(view.data(), data, size);
            work->input.buffers.push_back(C2Buffer::CreateLinearBuffer(block->share(0, static_cast<uint32_t>(size), C2Fence())));
        }
        work->worklets.emplace_back(new C2Worklet);
        std::list<std::unique_ptr<C2Work>> items;
        items.push_back(std::move(work));
        component->queue_nb(&items);
    };
    for (int i = 0;; ++i) {
        sp<ABuffer> csd;
        if (!format->findBuffer(("csd-" + std::to_string(i)).c_str(), &csd) || csd == nullptr) break;
        queue(csd->data(), csd->size(), 0, C2FrameData::FLAG_CODEC_CONFIG);
    }
    sp<ABuffer> sample = new ABuffer(4 << 20);
    for (;;) {
        sample->setRange(0, 0);
        if (extractor->readSampleData(sample) != OK) break;
        int64_t timeUs = 0;
        extractor->getSampleTime(&timeUs);
        queue(sample->data(), sample->size(), timeUs, 0);
        extractor->advance();
    }
    queue(nullptr, 0, 0, C2FrameData::FLAG_END_OF_STREAM);
    // Completed works in the order the component returned them.
    std::vector<std::unique_ptr<C2Work>> results;
    bool ended = false;
    {
        std::unique_lock<std::mutex> guard(listener->lock);
        while (!ended) {
            if (!listener->changed.wait_for(guard, std::chrono::seconds(30), [&] { return !listener->done.empty(); })) break;
            while (!listener->done.empty()) {
                auto work = std::move(listener->done.front());
                listener->done.pop_front();
                if (!work->worklets.empty() && (work->worklets.front()->output.flags & C2FrameData::FLAG_END_OF_STREAM)) ended = true;
                results.push_back(std::move(work));
            }
        }
    }
    Sha256 digest, image, times;
    uint64_t bytes = 0, imageBytes = 0, frames = 0;
    FILE* raw = nullptr;
    if (dump) {
        const char* slash = std::strrchr(path, '/');
        raw = std::fopen((std::string(dump) + "/" + (slash ? slash + 1 : path) + (video ? ".yuv" : ".pcm")).c_str(), "wb");
    }
    uint32_t rate = 0, channels = 0, outWidth = 0, outHeight = 0;
    int64_t firstUs = -1, lastUs = -1;
    bool ordered = true;
    // The client's colour format: flexible YUV, MediaCodec's default for a decoder's byte buffers.
    sp<AMessage> clientFormat = new AMessage;
    clientFormat->setInt32("color-format", 0x7F420888 /* COLOR_FormatYUV420Flexible */);
    int failures = 0;
    for (auto& work : results) {
        if (work->result != C2_OK && work->result != C2_NOT_FOUND) { std::printf("%s error=work:%d\n", label.c_str(), work->result); ++failures; break; }
        for (auto& worklet : work->worklets) {
            for (auto& update : worklet->output.configUpdate) {
                if (update->index() == C2StreamSampleRateInfo::output::PARAM_TYPE) rate = static_cast<C2StreamSampleRateInfo::output*>(update.get())->value;
                if (update->index() == C2StreamChannelCountInfo::output::PARAM_TYPE) channels = static_cast<C2StreamChannelCountInfo::output*>(update.get())->value;
            }
            const int64_t timeUs = static_cast<int64_t>(worklet->output.ordinal.timestamp.peekull());
            for (auto& buffer : worklet->output.buffers) {
                if (!buffer) continue;
                if (!video) {
                    for (const C2ConstLinearBlock& block : buffer->data().linearBlocks()) {
                        C2ReadView view = block.map().get();
                        digest.update(view.data(), view.capacity());
                        if (raw) std::fwrite(view.data(), 1, view.capacity(), raw);
                        bytes += view.capacity();
                    }
                    continue;
                }
                VideoOutput output;
                if (WrapGraphicOutput(buffer, clientFormat, &output) != OK) {
                    std::printf("%s error=graphic-output\n", label.c_str()); ++failures; continue;
                }
                digest.update(output.data->data(), output.data->size());
                bytes += output.data->size();
                const MediaImage2& picture = *reinterpret_cast<const MediaImage2*>(output.imageData->data());
                std::vector<uint8_t> planes = CompactImage(output.data->data(), picture);
                image.update(planes.data(), planes.size());
                if (raw) std::fwrite(planes.data(), 1, planes.size(), raw);
                imageBytes += planes.size();
                outWidth = picture.mWidth; outHeight = picture.mHeight;
                const std::string stamp = std::to_string(timeUs) + "\n";
                times.update(reinterpret_cast<const uint8_t*>(stamp.data()), stamp.size());
                if (lastUs >= 0 && timeUs <= lastUs) ordered = false;
                if (firstUs < 0) firstUs = timeUs;
                lastUs = timeUs;
                ++frames;
            }
        }
    }
    component->stop();
    component->release();
    if (raw) std::fclose(raw);
    if (failures) return 1;
    if (!ended) { std::printf("%s error=no-end-of-stream\n", label.c_str()); return 1; }
    if (!video) {
        std::printf("%s mime=%s decoder=%s rate=%u channels=%u bytes=%llu sha256=%s\n", label.c_str(), mime.c_str(), name.c_str(),
                    rate, channels, static_cast<unsigned long long>(bytes), digest.hex().c_str());
        return 0;
    }
    std::printf("%s mime=%s decoder=%s width=%u height=%u frames=%llu first_us=%lld last_us=%lld ordered=%d "
                "buffer_bytes=%llu buffer_sha256=%s image_bytes=%llu image_sha256=%s times_sha256=%s\n",
                label.c_str(), mime.c_str(), name.c_str(), outWidth, outHeight, static_cast<unsigned long long>(frames),
                static_cast<long long>(firstUs), static_cast<long long>(lastUs), ordered ? 1 : 0,
                static_cast<unsigned long long>(bytes), digest.hex().c_str(), static_cast<unsigned long long>(imageBytes),
                image.hex().c_str(), times.hex().c_str());
    return 0;
}

// Every sample of every track of a file, track by track, as VideoProbe.java
// (samples) reads them through MediaExtractor: the samples' data ("MIME SYNC
// SIZE\n" and the bytes) and their times ("MIME TIME\n") hashed apart, the
// times kept, the track types.
struct Samples {
    std::string kinds;
    std::string data;
    std::string times;
    std::vector<int64_t> timesUs;
    size_t tracks = 0;
};
Samples sampleDigest(const char* path) {
    Samples out;
    sp<NuMediaExtractor> extractor = new NuMediaExtractor(NuMediaExtractor::EntryPoint::OTHER);
    if (extractor->setDataSource(nullptr, path) != OK) { out.kinds = "error"; return out; }
    Sha256 data, times;
    out.tracks = extractor->countTracks();
    sp<ABuffer> sample = new ABuffer(4 << 20);
    for (size_t t = 0; t < extractor->countTracks(); ++t) {
        sp<AMessage> format;
        AString mime;
        extractor->getTrackFormat(t, &format);
        format->findString("mime", &mime);
        out.kinds += (t ? "+" : "") + std::string(mime.c_str());
        for (size_t i = 0; i < extractor->countTracks(); ++i) extractor->unselectTrack(i);
        extractor->selectTrack(t);
        extractor->seekTo(0, MediaSource::ReadOptions::SEEK_PREVIOUS_SYNC);
        for (;;) {
            sample->setRange(0, 0);
            if (extractor->readSampleData(sample) != OK) break;
            int64_t timeUs = 0;
            extractor->getSampleTime(&timeUs);
            sp<MetaData> meta;
            int32_t sync = 0;
            if (extractor->getSampleMeta(&meta) == OK) meta->findInt32(kKeyIsSyncFrame, &sync);
            const std::string head = std::string(mime.c_str()) + " " + std::to_string(sync ? 1 : 0) + " " + std::to_string(sample->size()) + "\n";
            data.update(reinterpret_cast<const uint8_t*>(head.data()), head.size());
            data.update(sample->data(), sample->size());
            const std::string time = std::string(mime.c_str()) + " " + std::to_string(timeUs) + "\n";
            times.update(reinterpret_cast<const uint8_t*>(time.data()), time.size());
            out.timesUs.push_back(timeUs);
            extractor->advance();
        }
    }
    out.data = data.hex();
    out.times = times.hex();
    return out;
}

// --remux OUTPUT INPUT (milestone 3): every sample of every track of INPUT
// through the original MediaMuxer (MPEG-4 for .mp4, WebM for .webm) into
// OUTPUT, as VideoProbe.java remuxes with android.media.MediaMuxer. Prints
// both files' samples: the data must be the original's; the times are what
// the writer stores (MPEG4Writer rounds B-frame times to its 90 kHz video
// timescale and composition offsets), checked against this reference.
int remux(const char* output, const char* input) {
    const bool webm = std::strstr(output, ".webm") != nullptr;
    const int fd = ::open(output, O_CREAT | O_TRUNC | O_RDWR | O_LARGEFILE, 0644);
    if (fd < 0) { std::printf("%s error=open\n", output); return 1; }
    sp<NuMediaExtractor> extractor = new NuMediaExtractor(NuMediaExtractor::EntryPoint::OTHER);
    if (extractor->setDataSource(nullptr, input) != OK) { std::printf("%s error=setDataSource\n", input); return 1; }
    MediaMuxer* muxer = MediaMuxer::create(fd, webm ? MediaMuxer::OUTPUT_FORMAT_WEBM : MediaMuxer::OUTPUT_FORMAT_MPEG_4);
    if (!muxer) { std::printf("%s error=create\n", output); return 1; }
    std::vector<ssize_t> map;
    for (size_t t = 0; t < extractor->countTracks(); ++t) {
        sp<AMessage> format;
        extractor->getTrackFormat(t, &format);
        map.push_back(muxer->addTrack(format));
        extractor->selectTrack(t);
    }
    if (muxer->start() != OK) { std::printf("%s error=start\n", output); return 1; }
    size_t written = 0;
    for (;;) {
        sp<ABuffer> sample = new ABuffer(4 << 20);
        sample->setRange(0, 0);
        if (extractor->readSampleData(sample) != OK) break;
        size_t track = 0;
        int64_t timeUs = 0;
        extractor->getSampleTrackIndex(&track);
        extractor->getSampleTime(&timeUs);
        sp<MetaData> meta;
        int32_t sync = 0;
        if (extractor->getSampleMeta(&meta) == OK) meta->findInt32(kKeyIsSyncFrame, &sync);
        // MediaCodec.BUFFER_FLAG_KEY_FRAME, as the app passes it.
        if (muxer->writeSampleData(sample, static_cast<size_t>(map[track]), timeUs, sync ? 1 : 0) != OK) {
            std::printf("%s error=write\n", output);
            return 1;
        }
        ++written;
        extractor->advance();
    }
    const status_t stopped = muxer->stop();
    delete muxer;
    ::close(fd);
    extractor.clear();
    const Samples before = sampleDigest(input), after = sampleDigest(output);
    int64_t delta = before.timesUs.size() == after.timesUs.size() ? 0 : -1;
    for (size_t i = 0; delta >= 0 && i < before.timesUs.size(); ++i) {
        delta = std::max<int64_t>(delta, std::llabs(before.timesUs[i] - after.timesUs[i]));
    }
    const char* slash = std::strrchr(output, '/');
    std::printf("remux=%s written=%zu stop=%d tracks=%zu samples=%zu same_data=%d max_time_delta_us=%lld data=%s:%s "
                "original_times=%s remuxed_times=%s\n", slash ? slash + 1 : output, written, stopped, after.tracks, after.timesUs.size(),
                before.kinds == after.kinds && before.data == after.data ? 1 : 0, static_cast<long long>(delta), after.kinds.c_str(),
                after.data.c_str(), before.times.c_str(), after.times.c_str());
    return stopped == OK && before.data == after.data ? 0 : 1;
}

// Every track kind a file has: its video first, then its audio (labelled
// PATH#audio when the file also has video).
int decodeFile(const char* path, const char* dump) {
    sp<NuMediaExtractor> extractor = new NuMediaExtractor(NuMediaExtractor::EntryPoint::OTHER);
    if (extractor->setDataSource(nullptr, path) != OK) { std::printf("%s error=setDataSource\n", path); return 1; }
    bool hasVideo = false, hasAudio = false;
    for (size_t i = 0; i < extractor->countTracks(); ++i) {
        sp<AMessage> f;
        AString mime;
        if (extractor->getTrackFormat(i, &f) != OK || !f->findString("mime", &mime)) continue;
        hasVideo = hasVideo || !strncmp(mime.c_str(), "video/", 6);
        hasAudio = hasAudio || !strncmp(mime.c_str(), "audio/", 6);
    }
    extractor.clear();
    int failures = 0;
    if (hasVideo) failures += decode(path, "video/", path, dump);
    if (hasAudio) failures += decode(path, "audio/", hasVideo ? std::string(path) + "#audio" : std::string(path), dump);
    if (!hasVideo && !hasAudio) { std::printf("%s error=no-track\n", path); ++failures; }
    return failures;
}

#ifdef _WIN32
// A fault is reported with its stack (image-relative addresses, resolved
// against the tool's symbols); the process then ends as it would have.
LONG WINAPI ReportFault(EXCEPTION_POINTERS* info) {
    CONTEXT context = *info->ContextRecord;
    std::fprintf(stderr, "media-codec-reference: exception 0x%08lx\n", info->ExceptionRecord->ExceptionCode);
    for (int frame = 0; frame < 48 && context.Rip; ++frame) {
        HMODULE module = nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(context.Rip), &module);
        char name[MAX_PATH] = "?";
        if (module) GetModuleFileNameA(module, name, MAX_PATH);
        const char* base = std::strrchr(name, '\\');
        std::fprintf(stderr, "media-codec-reference: frame %d rva=0x%llx %s\n", frame,
                     static_cast<unsigned long long>(module ? context.Rip - reinterpret_cast<DWORD64>(module) : context.Rip),
                     base ? base + 1 : name);
        DWORD64 image = 0;
        PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &image, nullptr);
        if (!function) {
            context.Rip = *reinterpret_cast<DWORD64*>(context.Rsp);
            context.Rsp += 8;
            continue;
        }
        PVOID data = nullptr;
        DWORD64 establisher = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, context.Rip, function, &context, &data, &establisher, nullptr);
    }
    std::fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif
}  // namespace

#ifdef ANDRODOS_REFERENCE_PLAYER
// --play FILE (milestone 3, Linux): the clip through the original MediaPlayer
// client (libmedia mediaplayer.cpp) over the in-process player service and
// NuPlayer, as android.media.MediaPlayer drives them: setDataSource on a
// descriptor, prepare, start, the completion event, a seek, and the sound
// the player wrote to its AudioSink (a real-time sink here, standing in for
// the host audio server: it consumes frames at the wall clock and reports
// them presented after its output latency).

extern "C" JavaVM* AndroDosMediaJavaVm() { return nullptr; }

namespace android {
// No compositor in the tool: a codec's Surface has no queue.
// No compositor in the tool: --play gives the player a counting queue of
// the picture's size (FromJava with no Surface), which keeps the number of
// pictures the decoder's renderer queued and a digest of each run of them.
std::atomic<uint64_t> gPosted{0};
sp<HostSurfaceProducer> HostSurfaceProducer::FromJava(JNIEnv*, jobject surface) {
    return surface == nullptr ? sp<HostSurfaceProducer>(new HostSurfaceProducer(nullptr, nullptr)) : nullptr;
}
HostSurfaceProducer::~HostSurfaceProducer() {}
// --play-slow: a window of its own size on a PC that needs this long for each picture.
std::atomic<int> gDrawMs{0};
bool HostSurfaceProducer::size(int* width, int* height) const {
    if (gDrawMs.load() == 0) return false;
    *width = 320; *height = 240;
    return true;
}
bool HostSurfaceProducer::post(const uint32_t*, int, int) const {
    if (const int ms = gDrawMs.load()) usleep(ms * 1000);
    gPosted.fetch_add(1);
    return true;
}

// The parts of the app runtime the player reaches (art/framework/windows:
// the Parcel bridge to a Java Parcel, the host audio server's ids). The
// tool has no Java Parcel (native Parcels hold no data) and allocates ids
// as AudioFlinger does: unique, increasing.
void* Parcel::writeInplace(size_t) { return nullptr; }
status_t Parcel::read(void*, size_t) const { return NO_INIT; }
void Parcel::setDataPosition(size_t) const {}
audio_unique_id_t AudioSystem::newAudioUniqueId(audio_unique_id_use_t use) {
    static std::atomic<int> next{1};
    return static_cast<audio_unique_id_t>((next.fetch_add(1) * AUDIO_UNIQUE_ID_USE_MAX) | use);
}

namespace {
// The reference sink: what the Windows player's AudioSink (jni/audio_output.cpp)
// gives NuPlayer over the host AudioTrack and the host audio server with its
// capture sink (audio_track.cpp, audio_flinger.cpp), at the wall clock:
// - a track of NuPlayer's suggested size that starts playing once it holds
//   its start threshold (one mixer period at its rate: 480 frames at 48 kHz),
//   or once stopped (a stopped track plays out what was written; a paused
//   one is reset);
// - the server takes 10 ms periods (480 frames at 48 kHz): the first as
//   soon as the track can play (its output starts with an empty buffer),
//   the next on a 10 ms grid from there, as the capture sink's clock does;
// - position: the frames taken since the start (0 once stopped or flushed);
//   timestamp: the frames taken at the last period and its time, none
//   (WOULD_BLOCK) before the first period after a start or once stopped;
// - getPlayedOutDurationUs as MediaPlayerService::AudioOutput's.
// ANDRODOS_REFERENCE_SINK=ideal (for experiments) gives the earlier sink:
// a 4096-frame buffer whose every frame is presented the moment the wall
// clock passes it.
class ReferenceSink : public HostAudioSink {
public:
    explicit ReferenceSink(audio_session_t session) : mSession(session) {
        const char* mode = getenv("ANDRODOS_REFERENCE_SINK");
        mIdeal = mode != nullptr && !strcmp(mode, "ideal");
    }
    bool ready() const override { return mOpen; }
    ssize_t bufferSize() const override { return frameCount() * frameSize(); }
    ssize_t frameCount() const override { return static_cast<ssize_t>(mFrameCount); }
    ssize_t channelCount() const override { return mChannels; }
    ssize_t frameSize() const override { return mChannels * 2; }
    uint32_t latency() const override { return mRate ? 40 + static_cast<uint32_t>(1000ULL * mFrameCount / mRate) : 40; }
    float msecsPerFrame() const override { return mRate ? 1000.0f / mRate : 0; }
    status_t getPosition(uint32_t* position) const override {
        std::lock_guard<std::mutex> guard(mLock);
        advance(now());
        *position = mClient == Client::Stopped && !mIdeal ? 0 : static_cast<uint32_t>(mConsumed - mBase);
        return OK;
    }
    status_t getTimestamp(AudioTimestamp& ts) const override {
        std::lock_guard<std::mutex> guard(mLock);
        const int64_t t = now();
        advance(t);
        int64_t at = t;
        if (mIdeal) {
            ts.mPosition = static_cast<uint32_t>(mConsumed - mBase);
        } else {
            if (mClient == Client::Stopped || mStampNs == 0) return WOULD_BLOCK;
            ts.mPosition = static_cast<uint32_t>(mStampPosition - mBase);
            at = mStampNs;
        }
        ts.mTime.tv_sec = static_cast<time_t>(at / 1000000000LL);
        ts.mTime.tv_nsec = static_cast<long>(at % 1000000000LL);
        if (ts.mPosition > 0 && !mStampSeen) {
            mStampSeen = true;
            event("timestamp", ts.mPosition);
        }
        return OK;
    }
    int64_t getPlayedOutDurationUs(int64_t nowUs) const override {
        if (!mRate) return 0;
        AudioTimestamp ts;
        uint32_t played = 0;
        int64_t atUs = nowUs;
        if (getTimestamp(ts) == OK) {
            played = ts.mPosition;
            atUs = ts.mTime.tv_sec * 1000000LL + ts.mTime.tv_nsec / 1000;
        }
        const int64_t us = static_cast<int64_t>(played) * 1000000LL / mRate + nowUs - atUs;
        return us > 0 ? us : 0;
    }
    status_t getFramesWritten(uint32_t* written) const override {
        std::lock_guard<std::mutex> guard(mLock);
        *written = static_cast<uint32_t>(mWritten - mBase);
        return OK;
    }
    audio_session_t getSessionId() const override { return mSession; }
    audio_stream_type_t getAudioStreamType() const override { return AUDIO_STREAM_MUSIC; }
    void setAudioStreamType(audio_stream_type_t) override {}
    void setVolume(float, float) override {}
    uint32_t getSampleRate() const override { return mRate; }
    int64_t getBufferDurationInUs() const override { return mRate ? static_cast<int64_t>(mFrameCount) * 1000000LL / mRate : 0; }
    audio_output_flags_t getFlags() const override { return AUDIO_OUTPUT_FLAG_NONE; }
    status_t open(uint32_t sampleRate, int channelCount, audio_channel_mask_t, audio_format_t format, int, AudioCallback cb,
                  const wp<RefBase>&, audio_output_flags_t, const audio_offload_info_t*, bool, uint32_t suggestedFrameCount) override {
        if (format != AUDIO_FORMAT_PCM_16_BIT || cb) return BAD_VALUE;
        std::lock_guard<std::mutex> guard(mLock);
        mRate = sampleRate;
        mChannels = channelCount;
        mOpen = true;
        // A new track (AudioOutput::open makes one): its counts start at 0.
        mFrameCount = mIdeal || !suggestedFrameCount ? 4096 : suggestedFrameCount;
        mThreshold = mIdeal ? 1 : (480ULL * sampleRate + 47999) / 48000;
        mWritten = mConsumed = mBase = mStampPosition = mGridConsumed = 0;
        mStampNs = 0;
        mClient = Client::Stopped;
        mServer = Server::Idle;
        mStampSeen = false;
        event("open", static_cast<uint32_t>(mThreshold));
        return OK;
    }
    void setPlayerIId(int32_t) override {}
    status_t start() override {
        std::lock_guard<std::mutex> guard(mLock);
        const int64_t t = now();
        advance(t);
        event("start");
        if (mClient == Client::Active) return OK;
        if (mClient == Client::Stopped) {
            // From stopped or flushed: position 0, and a new timestamp is needed.
            mBase = mConsumed;
            mStampNs = 0;
            mStampSeen = false;
            mServer = Server::Filling;
        } else if (mServer == Server::Paused) {
            mServer = Server::Active;
        }
        mClient = Client::Active;
        mGridNs = t;
        mGridConsumed = mConsumed;
        mTicks = 0;
        if (mServer == Server::Active || thresholdFilled()) activate(t);
        return OK;
    }
    ssize_t write(const void* buffer, size_t size, bool blocking) override {
        size_t frames = size / frameSize();
        if (!frames) return 0;   // less than a frame: nothing to write (AudioTrack::write)
        std::unique_lock<std::mutex> guard(mLock);
        for (;;) {
            advance(now());
            const uint64_t room = mFrameCount - std::min<uint64_t>(mFrameCount, mWritten - mConsumed);
            if (frames <= room || !blocking || mClient != Client::Active) {
                frames = static_cast<size_t>(std::min<uint64_t>(frames, room));
                break;
            }
            guard.unlock();
            usleep(2000);
            guard.lock();
        }
        if (!frames) return blocking ? 0 : WOULD_BLOCK;
        if (mWritten == mBase) event("first_write");
        digest.update(static_cast<const uint8_t*>(buffer), frames * frameSize());
        mWritten += frames;
        mTotal += frames;
        if (mClient == Client::Active && mServer == Server::Filling && thresholdFilled()) activate(now());
        return static_cast<ssize_t>(frames * frameSize());
    }
    void stop() override {
        std::lock_guard<std::mutex> guard(mLock);
        advance(now());
        event("stop");
        if (mClient == Client::Stopped) return;
        if (mServer == Server::Paused) {
            mConsumed = mWritten;
            mServer = Server::Stopped;
        } else if (mServer == Server::Filling) {
            mServer = Server::Stopping;
            if (mWritten > mConsumed) activate(now());
        } else if (mServer == Server::Active) {
            mServer = Server::Stopping;
        }
        mClient = Client::Stopped;
    }
    void flush() override {
        std::lock_guard<std::mutex> guard(mLock);
        event("flush");
        if (mClient == Client::Active) return;
        mConsumed = mWritten;
        mBase = mConsumed;
        mServer = Server::Stopped;
        mClient = Client::Stopped;
        mStampNs = 0;
    }
    void pause() override {
        std::lock_guard<std::mutex> guard(mLock);
        advance(now());
        event("pause");
        if (mClient != Client::Active) return;
        mClient = Client::Paused;
        if (mServer == Server::Active || mServer == Server::Filling) mServer = Server::Paused;
    }
    void close() override {
        std::lock_guard<std::mutex> guard(mLock);
        mOpen = false;
    }
    status_t setPlaybackRate(const AudioPlaybackRate& rate) override { return rate.mSpeed == 1.0f ? OK : BAD_VALUE; }
    status_t getPlaybackRate(AudioPlaybackRate* rate) override { *rate = AUDIO_PLAYBACK_RATE_DEFAULT; return OK; }
    media::VolumeShaper::Status applyVolumeShaper(const sp<media::VolumeShaper::Configuration>&,
                                                  const sp<media::VolumeShaper::Operation>&) override { return INVALID_OPERATION; }
    sp<media::VolumeShaper::State> getVolumeShaperState(int) override { return nullptr; }
    status_t setOutputDevice(audio_port_handle_t) override { return OK; }
    status_t getRoutedDeviceIds(DeviceIdVector& ids) override { ids.clear(); return OK; }
    status_t enableAudioDeviceCallback(bool) override { return OK; }

    uint64_t total() const { return mTotal; }
    Sha256 digest;

private:
    enum class Client { Stopped, Active, Paused };
    enum class Server { Idle, Filling, Active, Paused, Stopping, Stopped };
    static constexpr int64_t kPeriodNs = 10000000;   // the host mixer's period
    static int64_t now() {
        timespec t{};
        clock_gettime(CLOCK_MONOTONIC, &t);
        return t.tv_sec * 1000000000LL + t.tv_nsec;
    }
    bool thresholdFilled() const { return mWritten - mConsumed >= mThreshold; }
    // The track can play (its start threshold is filled, or it was resumed
    // or stopped): the server takes a period at once and the next ones on
    // a 10 ms grid from now.
    void activate(int64_t t) const {
        if (mServer == Server::Filling) mServer = Server::Active;
        mGridNs = t;
        mGridConsumed = mConsumed;
        mTicks = 0;
        if (!mIdeal) take(t);
    }
    void take(int64_t t) const {
        mConsumed += std::min<uint64_t>((480ULL * mRate + 47999) / 48000, mWritten - mConsumed);
        mStampPosition = mConsumed;
        mStampNs = t;
        if (mServer == Server::Stopping && mConsumed == mWritten) mServer = Server::Stopped;
    }
    // The server up to `t`, lazily: the sink is only observed through its calls.
    void advance(int64_t t) const {
        const bool clocked = mClient == Client::Active || mServer == Server::Stopping;
        if (!clocked) return;
        if (mIdeal) {
            const uint64_t due = mGridConsumed + static_cast<uint64_t>(t - mGridNs) * mRate / 1000000000ULL;
            mConsumed = std::max(mConsumed, std::min(mWritten, due));
            return;
        }
        if (mServer != Server::Active && mServer != Server::Stopping) return;
        const int64_t ticks = (t - mGridNs) / kPeriodNs;
        while (mTicks < ticks && mServer != Server::Stopped) {
            ++mTicks;
            take(mGridNs + mTicks * kPeriodNs);
        }
    }
    void event(const char* what, uint32_t value = 0) const {
        if (mEvents >= 60) return;
        ++mEvents;
        std::fprintf(stderr, "ANDRODOS_PLAYER_AUDIO_CLOCK event=%s written=%llu ts_position=%u at_us=%lld\n", what,
                     static_cast<unsigned long long>(mWritten - mBase), value, static_cast<long long>(now() / 1000));
    }
    audio_session_t mSession;
    mutable std::mutex mLock;
    bool mOpen = false, mIdeal = false;
    uint32_t mRate = 0;
    int mChannels = 2;
    uint64_t mFrameCount = 4096, mThreshold = 0, mWritten = 0, mTotal = 0, mBase = 0;
    mutable uint64_t mGridConsumed = 0;
    mutable uint64_t mConsumed = 0, mStampPosition = 0;
    mutable int64_t mStampNs = 0, mTicks = 0;
    mutable int64_t mGridNs = 0;
    Client mClient = Client::Stopped;
    mutable Server mServer = Server::Idle;
    mutable bool mStampSeen = false;
    mutable int mEvents = 0;
};
sp<ReferenceSink> gSink;
}  // namespace

sp<HostAudioSink> AndroDosCreateAudioSink(audio_session_t session) {
    gSink = new ReferenceSink(session);
    return gSink;
}
// MediaRecorder needs a microphone (jni/media_recorder.cpp): none here.
sp<IMediaRecorder> AndroDosCreateMediaRecorder(const content::AttributionSourceState&) { return nullptr; }
sp<IMediaMetadataRetriever> AndroDosCreateMetadataRetriever() { return nullptr; }
}  // namespace android

namespace {
struct PlayerEvents : public MediaPlayerListener {
    std::mutex lock;
    std::condition_variable changed;
    std::vector<std::string> events;
    void notify(int msg, int ext1, int ext2, const Parcel*) override {
        std::lock_guard<std::mutex> guard(lock);
        events.push_back(std::to_string(msg) + ":" + std::to_string(ext1) + ":" + std::to_string(ext2));
        changed.notify_all();
    }
    bool wait(int msg, int seconds) {
        std::unique_lock<std::mutex> guard(lock);
        return changed.wait_for(guard, std::chrono::seconds(seconds), [&] { return has(msg); });
    }
    // Playing, as an app with a progress bar: the position asked for every
    // 10 ms until the event. NuPlayer's renderer starts its clock from the
    // sink's timestamp when a client asks before the sound has anchored it
    // (Renderer::getCurrentPosition).
    bool play(const sp<MediaPlayer>& player, int msg, int seconds) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
        for (;;) {
            {
                std::unique_lock<std::mutex> guard(lock);
                if (changed.wait_for(guard, std::chrono::milliseconds(10), [&] { return has(msg); })) return true;
            }
            if (std::chrono::steady_clock::now() >= end) return false;
            int position = 0;
            player->getCurrentPosition(&position);
        }
    }
    bool has(int msg) const {
        const std::string prefix = std::to_string(msg) + ":";
        for (auto& e : events) if (!e.compare(0, prefix.size(), prefix)) return true;
        return false;
    }
    void clear() { std::lock_guard<std::mutex> guard(lock); events.clear(); }
    std::string list() {
        std::lock_guard<std::mutex> guard(lock);
        std::string out;
        for (auto& e : events) out += (out.empty() ? "" : ",") + e;
        return out;
    }
};

// The tool's own calls, timed as the sink's (CLOCK_MONOTONIC us), on stderr.
void mark(const char* what) {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    std::fprintf(stderr, "ANDRODOS_REFERENCE_PLAYER call=%s at_us=%lld\n", what, static_cast<long long>(t.tv_sec * 1000000LL + t.tv_nsec / 1000));
}

int play(const char* path) {
    AndroDosMediaHostInit();
    const int fd = ::open(path, O_RDONLY | O_LARGEFILE);
    if (fd < 0) { std::printf("play=%s error=open\n", path); return 1; }
    const off_t size = lseek(fd, 0, SEEK_END);
    sp<MediaPlayer> player = new MediaPlayer();
    sp<PlayerEvents> events = new PlayerEvents();
    player->setListener(events);
    // The video to a queue (MediaPlayer.setDisplay's path: the producer of a Surface).
    sp<IGraphicBufferProducer> queue = HostSurfaceProducer::FromJava(nullptr, nullptr);
    status_t err = player->setDataSource(fd, 0, size);
    ::close(fd);
    if (err == OK) err = player->setVideoSurfaceTexture(queue);
    if (err == OK) err = player->prepare();
    int duration = -1, width = 0, height = 0;
    player->getDuration(&duration);
    player->getVideoWidth(&width);
    player->getVideoHeight(&height);
    const std::string prepared = events->list();
    events->clear();
    const auto started = std::chrono::steady_clock::now();
    mark("start");
    if (err == OK) err = player->start();
    const bool completed = err == OK && events->play(player, MEDIA_PLAYBACK_COMPLETE, 15);
    const long long playedMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    int position = -1;
    player->getCurrentPosition(&position);
    const std::string played = events->list();
    const uint64_t frames = gSink != nullptr ? gSink->total() : 0;
    const std::string sound = gSink != nullptr ? gSink->digest.hex() : "";
    // The last picture is shown at its presentation time, which the
    // completion event can precede by up to a frame: counted a little later.
    usleep(300000);
    const uint64_t pictures = gPosted.load();
    // A seek back to 500 ms and playback to the end again.
    events->clear();
    mark("seek");
    bool seeked = player->seekTo(500) == OK && events->wait(MEDIA_SEEK_COMPLETE, 10);
    mark("seek_complete");
    int afterSeek = -1;
    player->getCurrentPosition(&afterSeek);
    mark("start");
    const bool replayed = seeked && player->start() == OK && events->play(player, MEDIA_PLAYBACK_COMPLETE, 15);
    player->stop();
    player->reset();   // releases the decoders: their renderers have shown what they were given
    player->disconnect();
    const uint64_t allPictures = gPosted.load();
    std::printf("play=%s err=%d duration_ms=%d video=%dx%d prepared_events=%s completed=%d played_ms=%lld position_ms=%d "
                "events=%s audio_frames=%llu audio_sha256=%s pictures=%llu seek=%d position_after_seek_ms=%d replayed=%d "
                "pictures_after_seek=%llu\n",
                path, err, duration, width, height, prepared.c_str(), completed ? 1 : 0, playedMs, position, played.c_str(),
                static_cast<unsigned long long>(frames), sound.c_str(), static_cast<unsigned long long>(pictures), seeked ? 1 : 0,
                afterSeek, replayed ? 1 : 0, static_cast<unsigned long long>(allPictures - pictures));
    return err == OK && completed ? 0 : 1;
}
// A window that draws slower than the video runs (MEDIA-HOST.md, "A decoder and its Surface"): pictures are left out, and the last
// ones come with the end of the sound and not after it.
int playSlow(const char* path, int drawMs) {
    AndroDosMediaHostInit();
    gDrawMs = drawMs;
    const int fd = ::open(path, O_RDONLY | O_LARGEFILE);
    if (fd < 0) { std::printf("play_slow=%s error=open\n", path); return 1; }
    sp<MediaPlayer> player = new MediaPlayer();
    sp<PlayerEvents> events = new PlayerEvents();
    player->setListener(events);
    status_t err = player->setDataSource(fd, 0, lseek(fd, 0, SEEK_END));
    ::close(fd);
    if (err == OK) err = player->setVideoSurfaceTexture(HostSurfaceProducer::FromJava(nullptr, nullptr));
    if (err == OK) err = player->prepare();
    int duration = 0;
    player->getDuration(&duration);
    if (err == OK) err = player->start();
    const bool completed = err == OK && events->play(player, MEDIA_PLAYBACK_COMPLETE, 15);
    usleep(300000 + 2 * drawMs * 1000);
    const uint64_t shown = gPosted.load();
    usleep(1000000);
    const uint64_t behind = gPosted.load() - shown;
    player->stop();
    player->reset();
    player->disconnect();
    const bool good = completed && behind == 0 && shown * drawMs >= static_cast<uint64_t>(duration) / 2;
    std::printf("play_slow=%s draw_ms=%d duration_ms=%d completed=%d pictures=%llu after_the_end=%llu %s\n", path, drawMs, duration, completed ? 1 : 0,
                static_cast<unsigned long long>(shown), static_cast<unsigned long long>(behind), good ? "passed" : "FAILED");
    return good ? 0 : 1;
}
}  // namespace
// How far MediaCodec's decoder runs ahead of its client (art/framework/MEDIA-HOST.md, "A decoder and its Surface"): one client
// gives no picture back until nothing more comes, one always keeps |hold| pictures. Every frame has to come in both.
int pace(const char* path, const std::string& label, size_t hold) {
    sp<NuMediaExtractor> extractor = new NuMediaExtractor(NuMediaExtractor::EntryPoint::OTHER);
    if (extractor->setDataSource(nullptr, path) != OK) { std::printf("%s pace error=setDataSource\n", label.c_str()); return 1; }
    sp<AMessage> format;
    AString mime;
    size_t track = 0;
    for (; track < extractor->countTracks(); ++track) {
        if (extractor->getTrackFormat(track, &format) == OK && format->findString("mime", &mime) && mime.startsWith("video/")) break;
    }
    if (track == extractor->countTracks()) return 0;   // a sound
    extractor->selectTrack(track);
    status_t err = OK;
    sp<MediaCodec> codec = MediaCodec::CreateByType(nullptr, mime, false, &err);
    if (codec == nullptr || codec->configure(format, nullptr, nullptr, 0) != OK || codec->start() != OK) {
        std::printf("%s pace error=codec:%d\n", label.c_str(), err);
        return 1;
    }
    std::list<size_t> held;
    size_t frames = 0, pictures = 0, most = 0;
    bool fed = false, ended = false, giving = hold > 0;
    int quiet = 0;
    while (!ended && quiet < 100) {
        ++quiet;
        size_t index, offset, size;
        int64_t timeUs;
        uint32_t flags;
        while (!fed && codec->dequeueInputBuffer(&index, 0) == OK) {
            quiet = 0;
            sp<MediaCodecBuffer> buffer;
            codec->getInputBuffer(index, &buffer);
            sp<ABuffer> bytes = new ABuffer(buffer->base(), buffer->capacity());
            fed = extractor->readSampleData(bytes) != OK;
            if (!fed) { extractor->getSampleTime(&timeUs); ++frames; }
            codec->queueInputBuffer(index, 0, fed ? 0 : bytes->size(), fed ? 0 : timeUs, fed ? MediaCodec::BUFFER_FLAG_EOS : 0);
            extractor->advance();
        }
        for (;;) {
            err = codec->dequeueOutputBuffer(&index, &offset, &size, &timeUs, &flags, 5000);
            if (err == INFO_FORMAT_CHANGED || err == INFO_OUTPUT_BUFFERS_CHANGED) continue;
            if (err != OK) break;
            quiet = 0;
            if (size) ++pictures;
            held.push_back(index);
            most = std::max(most, held.size());
            if (flags & MediaCodec::BUFFER_FLAG_EOS) ended = true;
            while (giving && held.size() > hold) { codec->releaseOutputBuffer(held.front()); held.pop_front(); }
        }
        if (quiet == 60 && !giving) {   // nothing more comes: from here on everything goes back at once
            giving = true;
            for (size_t each : held) codec->releaseOutputBuffer(each);
            held.clear();
            quiet = 0;
        }
    }
    codec->release();
    const bool passed = ended && pictures == frames && most <= 24;
    std::printf("%s pace hold=%zu frames=%zu pictures=%zu most=%zu ended=%d %s\n", label.c_str(), hold, frames, pictures, most, ended ? 1 : 0, passed ? "passed" : "FAILED");
    std::fflush(stdout);
    return passed ? 0 : 1;
}
#endif  // ANDRODOS_REFERENCE_PLAYER

// --record-tone DIRECTORY: three seconds of the microphone's test tone
// (engine/src/microphone_protocol.h) through what MediaRecorder writes with
// (player/recorder_writer.cpp), one file per kind.
int record_tone(const std::string& directory) {
    using Writer = RecorderWriter;
    const struct { const char* name; Writer::Config config; } files[] = {
        {"tone-lc-44100-mono.m4a", {Writer::MPEG_4, Writer::LC, 44100, 1, 64000}},
        {"tone-lc-48000-stereo.m4a", {Writer::MPEG_4, Writer::LC, 48000, 2, 128000}},
        {"tone-lc-16000-mono.3gp", {Writer::THREE_GPP, Writer::LC, 16000, 1, 24000}},
        {"tone-lc-8000-mono.3gp", {Writer::THREE_GPP, Writer::LC, 8000, 1, 12200}},
        {"tone-he-44100-mono.m4a", {Writer::MPEG_4, Writer::HE, 44100, 1, 32000}},
        {"tone-lc-44100-mono.aac", {Writer::ADTS, Writer::LC, 44100, 1, 64000}},
    };
    int failures = 0;
    for (const auto& file : files) {
        const std::string path = directory + "/" + file.name;
#ifdef _WIN32
        const int fd = _open(path.c_str(), _O_CREAT | _O_TRUNC | _O_RDWR | _O_BINARY, _S_IREAD | _S_IWRITE);
#else
        const int fd = open(path.c_str(), O_CREAT | O_TRUNC | O_RDWR, 0600);
#endif
        std::unique_ptr<Writer> writer = fd < 0 ? nullptr : Writer::Create(fd, file.config);
        if (fd >= 0) close(fd);
        status_t result = writer != nullptr ? static_cast<status_t>(OK) : static_cast<status_t>(BAD_VALUE);
        const int rate = file.config.rate, channels = file.config.channels;
        // Blocks of the microphone's size, not the encoder's.
        std::vector<int16_t> block(static_cast<size_t>(rate / 100 * channels));
        for (int64_t at = 0; result == OK && at < 3 * rate; at += rate / 100) {
            for (int i = 0; i < rate / 100; ++i)
                for (int c = 0; c < channels; ++c)
                    block[static_cast<size_t>(i * channels + c)] = static_cast<int16_t>(
                        std::lrint(androdos::microphone::tone(static_cast<uint64_t>(at + i), static_cast<uint32_t>(rate), static_cast<uint32_t>(c)) * 32768));
            result = writer->write(block.data(), static_cast<size_t>(rate / 100));
        }
        if (result == OK) result = writer->stop();
        std::printf("recorded %s result=%d bytes=%lld\n", file.name, result, static_cast<long long>(writer != nullptr ? writer->bytes() : 0));
        failures += result != OK;
    }
    // Nothing recorded is an error, as MediaRecorder.stop() right after start() is.
    {
        const std::string path = directory + "/empty.m4a.tmp";
#ifdef _WIN32
        const int fd = _open(path.c_str(), _O_CREAT | _O_TRUNC | _O_RDWR | _O_BINARY, _S_IREAD | _S_IWRITE);
#else
        const int fd = open(path.c_str(), O_CREAT | O_TRUNC | O_RDWR, 0600);
#endif
        std::unique_ptr<Writer> writer = Writer::Create(fd, {Writer::MPEG_4, Writer::LC, 44100, 1, 64000});
        if (fd >= 0) close(fd);
        const bool refused = writer != nullptr && writer->stop() != OK;
        writer.reset();
        std::remove(path.c_str());
        std::printf("recorded nothing refused=%d\n", refused ? 1 : 0);
        failures += !refused;
    }
    return failures;
}

int main(int argc, char** argv) {
#ifdef _WIN32
    SetUnhandledExceptionFilter(ReportFault);
#endif
    std::fprintf(stderr, "media-codec-reference: %d file(s)\n", argc - 1);
    std::fflush(stderr);
    AndroDosMediaHostInit();
    // media-codec-reference [--dump DIRECTORY] FILE...: --dump also writes
    // each file's PCM to DIRECTORY/NAME.pcm.
    int failures = 0;
    const char* dump = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--dump") && i + 1 < argc) { dump = argv[++i]; continue; }
#ifdef ANDRODOS_REFERENCE_PLAYER
        if (!std::strcmp(argv[i], "--pace")) {   // --pace FILE...: only this
            for (++i; i < argc; ++i)
                for (size_t hold : {size_t{0}, size_t{1}, size_t{3}}) failures += pace(argv[i], std::string(argv[i]).substr(std::string(argv[i]).rfind('/') + 1), hold);
            return failures ? 1 : 0;
        }
#endif
        if (!std::strcmp(argv[i], "--remux") && i + 2 < argc) { failures += remux(argv[i + 1], argv[i + 2]); i += 2; continue; }
        if (!std::strcmp(argv[i], "--record-tone") && i + 1 < argc) { failures += record_tone(argv[++i]); std::fflush(stdout); continue; }
#ifdef ANDRODOS_REFERENCE_PLAYER
        if (!std::strcmp(argv[i], "--play-slow") && i + 1 < argc) return playSlow(argv[i + 1], 150);
        if (!std::strcmp(argv[i], "--play") && i + 1 < argc) { failures += play(argv[++i]); continue; }
#endif
        failures += decodeFile(argv[i], dump);
        std::fflush(stdout);
    }
    // Leave as an Android process does: without running static destructors.
    // Detached framework threads are still waiting on static objects
    // (RemoteMediaExtractor's "mediaCloser" thread on its condition
    // variable); glibc's exit() would destroy that condition variable under
    // the waiting thread and block forever (seen on one CPU and on CI).
    std::fflush(nullptr);
    std::_Exit(failures ? 1 : 0);
}
