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
#include <fcntl.h>
#include <unistd.h>
#include <media/stagefright/MediaMuxer.h>
#include <media/stagefright/MediaSource.h>
#include <media/stagefright/MetaData.h>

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
        if (!std::strcmp(argv[i], "--remux") && i + 2 < argc) { failures += remux(argv[i + 1], argv[i + 2]); i += 2; continue; }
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
