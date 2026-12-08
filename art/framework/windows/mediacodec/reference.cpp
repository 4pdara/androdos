// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// media-codec-reference (Linux, scripts/media-codec-build.py --target linux):
// decodes each file through the original extractors (NuMediaExtractor, the
// extractor plugins) and the original Codec2 software decoders of the
// platform component store, and prints the decoded PCM's SHA-256. This is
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

int decode(const char* path, const char* dump) {
    sp<NuMediaExtractor> extractor = new NuMediaExtractor(NuMediaExtractor::EntryPoint::OTHER);
    status_t err = extractor->setDataSource(nullptr, path);
    if (err != OK) { std::printf("%s error=setDataSource:%d\n", path, err); return 1; }
    size_t track = SIZE_MAX;
    sp<AMessage> format;
    AString mime;
    for (size_t i = 0; i < extractor->countTracks(); ++i) {
        sp<AMessage> f;
        if (extractor->getTrackFormat(i, &f) == OK && f->findString("mime", &mime) && !strncmp(mime.c_str(), "audio/", 6)) {
            track = i; format = f; break;
        }
    }
    if (track == SIZE_MAX) { std::printf("%s error=no-audio-track\n", path); return 1; }
    extractor->selectTrack(track);
    const std::string name = decoder_for(mime.c_str());
    if (name.empty()) { std::printf("%s error=no-decoder mime=%s\n", path, mime.c_str()); return 1; }
    std::shared_ptr<C2ComponentStore> store = GetCodec2PlatformComponentStore();
    std::shared_ptr<C2Component> component;
    if (store->createComponent(name, &component) != C2_OK) { std::printf("%s error=create\n", path); return 1; }
    auto listener = std::make_shared<Listener>();
    component->setListener_vb(listener, C2_MAY_BLOCK);
    std::shared_ptr<C2BlockPool> pool;
    GetCodec2BlockPool(C2BlockPool::BASIC_LINEAR, nullptr, &pool);
    if (component->start() != C2_OK) { std::printf("%s error=start\n", path); return 1; }
    uint64_t index = 0;
    auto queue = [&](const uint8_t* data, size_t size, int64_t timeUs, uint32_t flags) {
        auto work = std::make_unique<C2Work>();
        work->input.flags = static_cast<C2FrameData::flags_t>(flags);
        work->input.ordinal.timestamp = static_cast<uint64_t>(timeUs);
        work->input.ordinal.frameIndex = index++;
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
    sp<ABuffer> sample = new ABuffer(1 << 20);
    for (;;) {
        sample->setRange(0, 0);
        if (extractor->readSampleData(sample) != OK) break;
        int64_t timeUs = 0;
        extractor->getSampleTime(&timeUs);
        queue(sample->data(), sample->size(), timeUs, 0);
        extractor->advance();
    }
    queue(nullptr, 0, 0, C2FrameData::FLAG_END_OF_STREAM);
    std::map<uint64_t, std::unique_ptr<C2Work>> results;
    bool ended = false;
    {
        std::unique_lock<std::mutex> guard(listener->lock);
        while (!ended) {
            if (!listener->changed.wait_for(guard, std::chrono::seconds(30), [&] { return !listener->done.empty(); })) break;
            while (!listener->done.empty()) {
                auto work = std::move(listener->done.front());
                listener->done.pop_front();
                if (!work->worklets.empty() && (work->worklets.front()->output.flags & C2FrameData::FLAG_END_OF_STREAM)) ended = true;
                const uint64_t key = work->input.ordinal.frameIndex.peeku();
                results[key] = std::move(work);
            }
        }
    }
    component->stop();
    component->release();
    Sha256 digest;
    uint64_t bytes = 0;
    FILE* pcm = nullptr;
    if (dump) {
        const char* slash = std::strrchr(path, '/');
        pcm = std::fopen((std::string(dump) + "/" + (slash ? slash + 1 : path) + ".pcm").c_str(), "wb");
    }
    uint32_t rate = 0, channels = 0;
    for (auto& [key, work] : results) {
        if (work->result != C2_OK && work->result != C2_NOT_FOUND) { std::printf("%s error=work:%d\n", path, work->result); return 1; }
        for (auto& worklet : work->worklets) {
            for (auto& update : worklet->output.configUpdate) {
                if (update->index() == C2StreamSampleRateInfo::output::PARAM_TYPE) rate = static_cast<C2StreamSampleRateInfo::output*>(update.get())->value;
                if (update->index() == C2StreamChannelCountInfo::output::PARAM_TYPE) channels = static_cast<C2StreamChannelCountInfo::output*>(update.get())->value;
            }
            for (auto& buffer : worklet->output.buffers) {
                if (!buffer) continue;
                for (const C2ConstLinearBlock& block : buffer->data().linearBlocks()) {
                    C2ReadView view = block.map().get();
                    digest.update(view.data(), view.capacity());
                    if (pcm) std::fwrite(view.data(), 1, view.capacity(), pcm);
                    bytes += view.capacity();
                }
            }
        }
    }
    if (pcm) std::fclose(pcm);
    if (!ended) { std::printf("%s error=no-end-of-stream\n", path); return 1; }
    std::printf("%s mime=%s decoder=%s rate=%u channels=%u bytes=%llu sha256=%s\n", path, mime.c_str(), name.c_str(), rate, channels,
                static_cast<unsigned long long>(bytes), digest.hex().c_str());
    return 0;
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
        failures += decode(argv[i], dump);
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
