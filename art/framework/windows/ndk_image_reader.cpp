// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libmediandk.so's AImageReader_* and AImage_* for apps' ELF libraries
// (art/windows/NDK-HOST.md, "The rest of the NDK's system libraries"), as
// frameworks/av/media/ndk NdkImageReader.cpp and NdkImage.cpp answer: a reader
// is a compositor queue whose frames come here, as android.media.ImageReader's
// (image_reader.cpp, whose formats and planes these are). The GPU cannot take
// a picture's AHardwareBuffer here (art/windows/java/ndk_buffer.cpp), so a
// reader for the GPU, the compositor or the video encoder is not supported.
// Fences are never pending: -1. System V: the app's code calls them.
#include "image_reader.h"
#include "ndk_graphics.h"
#include "texture_queue.h"
#include "../../../engine/src/camera_frame.h"
#include <system/graphics.h>
#include <windows.h>

#include <condition_variable>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <new>
#include <thread>
#include <vector>

struct AHardwareBuffer;
struct AImage;
struct AImageReader;

namespace {
enum : int {
    kOk = 0, kUnknown = -10000, kUnsupported = -10002, kInvalidObject = -10003, kInvalidParameter = -10004,
    kNoBuffer = -30001, kMaxImages = -30002, kCannotLock = -30003,
};
constexpr int kJpeg = 0x100, kPrivate = 0x22, kYuv = 0x23;  // AIMAGE_FORMAT_*, else the HAL's numbers
constexpr uint64_t kCpuRead = 0xf, kCpuOften = 0x3, kCpu = 0xff, kCpuWriteOften = 0x30;
constexpr int32_t kSpaceJfif = 0x8C20000;

// ---- The buffer functions of the VM's module.
struct Desc { uint32_t width, height, layers, format; uint64_t usage; uint32_t stride, rfu0; uint64_t rfu1; };
struct Planes { uint32_t count; struct { void* data; uint32_t pixel_stride, row_stride; } planes[4]; };
struct Buffers {
    int (SYSV* allocate)(const Desc*, AHardwareBuffer**) = nullptr;
    void (SYSV* release)(AHardwareBuffer*) = nullptr;
    int (SYSV* lock_planes)(AHardwareBuffer*, uint64_t, int32_t, const void*, Planes*) = nullptr;
    int (SYSV* unlock)(AHardwareBuffer*, int32_t*) = nullptr;
};
const Buffers* buffers() {
    static const Buffers* functions = []() -> const Buffers* {
        HMODULE vm = GetModuleHandleW(L"AndroDosArtVm.dll");
        using Symbol = void* (*)(const char*);
        auto symbol = vm ? reinterpret_cast<Symbol>(reinterpret_cast<void*>(GetProcAddress(vm, "AndroDosArtVmNdkSymbol"))) : nullptr;
        if (!symbol) return nullptr;
        static Buffers f;
        f.allocate = reinterpret_cast<decltype(f.allocate)>(symbol("AHardwareBuffer_allocate"));
        f.release = reinterpret_cast<decltype(f.release)>(symbol("AHardwareBuffer_release"));
        f.lock_planes = reinterpret_cast<decltype(f.lock_planes)>(symbol("AHardwareBuffer_lockPlanes"));
        f.unlock = reinterpret_cast<decltype(f.unlock)>(symbol("AHardwareBuffer_unlock"));
        return f.allocate && f.release && f.lock_planes && f.unlock ? &f : nullptr;
    }();
    return functions;
}
void enter_elf_thread() {
    using Enter = void (*)();
    static const Enter enter = [] {
        HMODULE vm = GetModuleHandleW(L"AndroDosArtVm.dll");
        return vm ? reinterpret_cast<Enter>(reinterpret_cast<void*>(GetProcAddress(vm, "AndroDosArtVmEnterElfThread"))) : nullptr;
    }();
    if (enter) enter();
}

struct ImageListener { void* context; void (SYSV* available)(void* context, AImageReader*); };
struct BufferListener { void* context; void (SYSV* removed)(void* context, AImageReader*, AHardwareBuffer*); };

struct Picture {
    int width = 0, height = 0;
    int64_t time_ns = 0;
    std::vector<uint8_t> bytes;
    AHardwareBuffer* buffer = nullptr;  // made when it is asked for, and used again with the picture's memory
    int buffer_width = 0, buffer_height = 0;
    bool filled = false;
};
struct Shared {
    std::mutex lock;
    std::condition_variable changed;
    int width = 0, height = 0, format = 0, hal = 0, most = 1, held = 0;
    int32_t dataspace = 0;
    uint64_t usage = 0;
    bool closed = false;
    std::deque<std::unique_ptr<Picture>> waiting;
    std::vector<std::unique_ptr<Picture>> spare;
    AImageReader* reader = nullptr;
    ImageListener listener{};
    BufferListener removed{};
    uint64_t arrived = 0;  // pictures the listener was not told of
    bool full() const { return held + static_cast<int>(waiting.size()) > most; }
};
// A picture that will not be used again (outside the lock): the app is told of its buffer.
void drop(Shared& shared, std::unique_ptr<Picture> picture) {
    if (!picture || !picture->buffer) return;
    BufferListener removed{};
    AImageReader* reader = nullptr;
    {
        std::lock_guard<std::mutex> hold(shared.lock);
        if (!shared.closed) { removed = shared.removed; reader = shared.reader; }
    }
    if (removed.removed) { enter_elf_thread(); removed.removed(removed.context, reader, picture->buffer); }
    buffers()->release(picture->buffer);
}

// ---- What draws into the reader's window (image_reader.cpp's post).
template <typename Make> int post(Shared& shared, int width, int height, int64_t time_ns, bool drop_oldest, Make make) {
    std::unique_ptr<Picture> picture;
    {
        std::lock_guard<std::mutex> hold(shared.lock);
        if (shared.closed || (shared.full() && !drop_oldest)) return 0;
        if (!shared.spare.empty()) { picture = std::move(shared.spare.back()); shared.spare.pop_back(); }
    }
    if (picture && picture->buffer && (picture->buffer_width != width || picture->buffer_height != height)) drop(shared, std::move(picture));
    try {
        if (!picture) picture = std::make_unique<Picture>();
        picture->width = width; picture->height = height; picture->time_ns = time_ns; picture->filled = false;
        if (!make(picture->bytes)) return 0;
    } catch (const std::bad_alloc&) { return 0; }
    std::lock_guard<std::mutex> hold(shared.lock);
    if (shared.closed) return 0;
    while (shared.full() && !shared.waiting.empty()) { shared.spare.push_back(std::move(shared.waiting.front())); shared.waiting.pop_front(); }
    if (shared.full()) return 0;  // the app holds every image
    shared.waiting.push_back(std::move(picture));
    ++shared.arrived;
    shared.changed.notify_all();
    return 1;
}
struct Taker final : AndroDosPictureTaker {
    std::shared_ptr<Shared> shared;
    explicit Taker(std::shared_ptr<Shared> s) : shared(std::move(s)) {}
    void format(AndroDosImageFormat* out) override { *out = {shared->width, shared->height, shared->hal, shared->dataspace, shared->usage}; }
    int nv21(JNIEnv*, const uint8_t* pixels, int width, int height, int64_t time_ns) override {
        if (shared->hal != HAL_PIXEL_FORMAT_YCbCr_420_888) return 0;
        return post(*shared, width, height, time_ns, false, [&](std::vector<uint8_t>& out) {
            out.assign(pixels, pixels + androdos::camera::nv21_bytes(width, height));
            return true;
        });
    }
    int jpeg(JNIEnv*, const uint8_t* file, size_t size, int64_t time_ns) override {
        if (shared->hal != HAL_PIXEL_FORMAT_BLOB) return 0;
        return post(*shared, shared->width, shared->height, time_ns, false, [&](std::vector<uint8_t>& out) { out.assign(file, file + size); return true; });
    }
};
AndroDosPictureTaker* taker(void* context) { return static_cast<AndroDosPictureTaker*>(context); }
int sink_picture(void* context, JNIEnv*, const uint32_t* bgra, int width, int height, int64_t time_ns) {
    Shared& shared = *static_cast<Taker*>(taker(context))->shared;
    // A PRIVATE picture has no planes; its buffer is RGBA.
    const int format = shared.hal == HAL_PIXEL_FORMAT_IMPLEMENTATION_DEFINED ? static_cast<int>(HAL_PIXEL_FORMAT_RGBA_8888) : shared.hal;
    return post(shared, width, height, AndroDosPictureTime(time_ns), true,
                [&](std::vector<uint8_t>& out) { return AndroDosImageFromBgra(format, bgra, width, height, out); });
}
void sink_release(void* context) { delete taker(context); }
const AndroDosImageSink sink{sink_picture, sink_release};
}  // namespace

struct AImageReader {
    std::shared_ptr<Shared> shared;
    void* queue = nullptr;
    ANativeWindow* window = nullptr;  // the app's until the reader's end
    std::thread teller;
};
struct AImage {
    std::shared_ptr<Shared> shared;
    std::unique_ptr<Picture> picture;
};

namespace {
// The thread onImageAvailable is called on (the original's "AImageReader" looper).
void tell(std::shared_ptr<Shared> shared) {
    enter_elf_thread();
    std::unique_lock<std::mutex> hold(shared->lock);
    for (;;) {
        shared->changed.wait(hold, [&] { return shared->closed || shared->arrived; });
        if (shared->closed) return;
        --shared->arrived;
        const ImageListener listener = shared->listener;
        if (!listener.available) continue;
        hold.unlock();
        listener.available(listener.context, shared->reader);
        hold.lock();
    }
}
int hal_of(int format) { return format == kJpeg ? static_cast<int>(HAL_PIXEL_FORMAT_BLOB) : format; }
int reader_make(int32_t width, int32_t height, int32_t format, uint64_t usage, int32_t most, int32_t dataspace, AImageReader** out) {
    if (!out || width < 1 || height < 1 || most < 1 || most > 64) return kInvalidParameter;
    *out = nullptr;
    switch (format) {
        case HAL_PIXEL_FORMAT_RGBA_8888: case HAL_PIXEL_FORMAT_RGBX_8888: case HAL_PIXEL_FORMAT_RGB_888: case HAL_PIXEL_FORMAT_RGB_565: case kYuv: case kJpeg: break;
        case kPrivate: if (usage & kCpuOften) return kInvalidParameter; break;  // it has no planes to read
        default: return kUnsupported;
    }
    if (usage & ~kCpu) return kUnsupported;
    const auto* bridge = AndroDosWindowBridge();
    if (!bridge) return kUnknown;
    auto shared = std::make_shared<Shared>();
    shared->width = width; shared->height = height; shared->format = format; shared->hal = hal_of(format);
    shared->most = most; shared->usage = usage; shared->dataspace = dataspace;
    auto context = std::make_unique<Taker>(shared);
    void* queue = bridge->image_create(&sink, static_cast<AndroDosPictureTaker*>(context.get()), width, height, shared->hal);
    if (!queue) return kUnknown;
    context.release();
    auto* reader = new AImageReader;
    reader->shared = shared; reader->queue = queue; reader->window = AndroDosWindowOfQueue(bridge->retain(queue));
    shared->reader = reader;
    *out = reader;
    return kOk;
}
int32_t space_of(int format) { return format == kYuv || format == kJpeg ? kSpaceJfif : 0; }  // PublicFormatUtils' mapping
SYSV int reader_new(int32_t width, int32_t height, int32_t format, int32_t most, AImageReader** out) {
    return reader_make(width, height, format, format == kPrivate ? 0 : kCpuOften, most, space_of(format), out);
}
SYSV int reader_new_usage(int32_t width, int32_t height, int32_t format, uint64_t usage, int32_t most, AImageReader** out) {
    return reader_make(width, height, format, usage, most, space_of(format), out);
}
SYSV int reader_new_space(int32_t width, int32_t height, uint64_t usage, int32_t most, uint32_t buffer_format, int32_t dataspace, AImageReader** out) {
    const int format = static_cast<int>(buffer_format) == HAL_PIXEL_FORMAT_BLOB && dataspace == kSpaceJfif ? kJpeg : static_cast<int>(buffer_format);
    return reader_make(width, height, format, usage, most, dataspace, out);
}
SYSV void reader_delete(AImageReader* reader) {
    if (!reader) return;
    Shared& shared = *reader->shared;
    std::deque<std::unique_ptr<Picture>> waiting;
    std::vector<std::unique_ptr<Picture>> spare;
    {
        std::lock_guard<std::mutex> hold(shared.lock);
        shared.closed = true;
        waiting.swap(shared.waiting);
        spare.swap(shared.spare);
        shared.changed.notify_all();
    }
    // An app may end the reader in its own callback.
    if (reader->teller.joinable()) { if (reader->teller.get_id() == std::this_thread::get_id()) reader->teller.detach(); else reader->teller.join(); }
    for (auto& picture : waiting) drop(shared, std::move(picture));
    for (auto& picture : spare) drop(shared, std::move(picture));
    AndroDosReleaseWindow(reader->window);
    AndroDosWindowBridge()->texture_abandon(reader->queue);
    AndroDosWindowBridge()->release(reader->queue);
    delete reader;
}
SYSV int reader_window(AImageReader* reader, ANativeWindow** out) {
    if (!reader || !out) return kInvalidParameter;
    *out = reader->window;
    return kOk;
}
template <int Shared::*Field> SYSV int reader_get(const AImageReader* reader, int32_t* out) {
    if (!reader || !out) return kInvalidParameter;
    *out = (*reader->shared).*Field;
    return kOk;
}
SYSV int reader_next(AImageReader* reader, AImage** out) {
    if (!reader || !out) return kInvalidParameter;
    *out = nullptr;
    Shared& shared = *reader->shared;
    std::lock_guard<std::mutex> hold(shared.lock);
    if (shared.held >= shared.most) return kMaxImages;
    if (shared.waiting.empty()) return kNoBuffer;
    *out = new AImage{reader->shared, std::move(shared.waiting.front())};
    shared.waiting.pop_front();
    ++shared.held;
    return kOk;
}
SYSV int reader_latest(AImageReader* reader, AImage** out) {
    if (!reader || !out) return kInvalidParameter;
    {
        Shared& shared = *reader->shared;
        std::lock_guard<std::mutex> hold(shared.lock);
        while (shared.held < shared.most && shared.waiting.size() > 1) { shared.spare.push_back(std::move(shared.waiting.front())); shared.waiting.pop_front(); }
    }
    return reader_next(reader, out);
}
SYSV int reader_next_async(AImageReader* reader, AImage** out, int* fence) { if (!fence) return kInvalidParameter; *fence = -1; return reader_next(reader, out); }
SYSV int reader_latest_async(AImageReader* reader, AImage** out, int* fence) { if (!fence) return kInvalidParameter; *fence = -1; return reader_latest(reader, out); }
SYSV int reader_listen(AImageReader* reader, const ImageListener* listener) {
    if (!reader) return kInvalidParameter;
    Shared& shared = *reader->shared;
    std::lock_guard<std::mutex> hold(shared.lock);
    shared.listener = listener ? *listener : ImageListener{};
    shared.arrived = 0;  // of the pictures from here on
    if (shared.listener.available && !reader->teller.joinable()) reader->teller = std::thread(tell, reader->shared);
    return kOk;
}
SYSV int reader_listen_removed(AImageReader* reader, const BufferListener* listener) {
    if (!reader) return kInvalidParameter;
    std::lock_guard<std::mutex> hold(reader->shared->lock);
    reader->shared->removed = listener ? *listener : BufferListener{};
    return kOk;
}

// ---- AImage. One whose reader was deleted answers INVALID_OBJECT.
int image_check(const AImage* image, const void* out) {
    if (!image || !out) return kInvalidParameter;
    std::lock_guard<std::mutex> hold(image->shared->lock);
    return image->shared->closed ? kInvalidObject : kOk;
}
SYSV void image_delete(AImage* image) {
    if (!image) return;
    std::unique_ptr<AImage> own(image);
    Shared& shared = *own->shared;
    {
        std::lock_guard<std::mutex> hold(shared.lock);
        --shared.held;
        if (!shared.closed) shared.spare.push_back(std::move(own->picture));
    }
    drop(shared, std::move(own->picture));
}
void close_fence(int fence) { if (fence >= 0) if (const auto call = AndroDosAppSystemCall()) call(3, fence, 0, 0, 0); }
SYSV void image_delete_async(AImage* image, int fence) { close_fence(fence); image_delete(image); }
SYSV int image_width(const AImage* image, int32_t* out) { if (out) *out = -1; const int r = image_check(image, out); if (!r) *out = image->picture->width; return r; }
SYSV int image_height(const AImage* image, int32_t* out) { if (out) *out = -1; const int r = image_check(image, out); if (!r) *out = image->picture->height; return r; }
SYSV int image_format(const AImage* image, int32_t* out) { if (out) *out = -1; const int r = image_check(image, out); if (!r) *out = image->shared->format; return r; }
SYSV int image_time(const AImage* image, int64_t* out) { if (out) *out = -1; const int r = image_check(image, out); if (!r) *out = image->picture->time_ns; return r; }
SYSV int image_space(const AImage* image, int32_t* out) { if (out) *out = 0; const int r = image_check(image, out); if (!r) *out = image->shared->dataspace; return r; }
struct CropRect { int32_t left, top, right, bottom; };
SYSV int image_crop(const AImage* image, CropRect* out) {
    if (out) *out = {-1, -1, -1, -1};
    const int r = image_check(image, out);
    if (!r) *out = {0, 0, image->picture->width, image->picture->height};
    return r;
}
SYSV int image_planes(const AImage* image, int32_t* out) {
    if (out) *out = -1;
    const int r = image_check(image, out);
    if (!r) *out = image->shared->format == kPrivate ? 0 : image->shared->format == kYuv ? 3 : 1;
    return r;
}
int plane_of(const AImage* image, int index, const void* out, AndroDosImagePlaneAt* at) {
    if (const int r = image_check(image, out)) return r;
    const Picture& p = *image->picture;
    if (index < 0 || index > 2) return kInvalidParameter;
    if (!(image->shared->usage & kCpuRead)) return kCannotLock;
    return AndroDosImagePlane(image->shared->hal, p.width, p.height, p.bytes.size(), index, at) ? kOk : kInvalidParameter;
}
SYSV int image_pixel_stride(const AImage* image, int index, int32_t* out) {
    if (out) *out = -1;
    AndroDosImagePlaneAt at{};
    if (const int r = plane_of(image, index, out, &at)) return r;
    if (image->shared->format == kJpeg) return kUnsupported;  // a file has no rows
    *out = at.pixel;
    return kOk;
}
SYSV int image_row_stride(const AImage* image, int index, int32_t* out) {
    if (out) *out = -1;
    AndroDosImagePlaneAt at{};
    if (const int r = plane_of(image, index, out, &at)) return r;
    if (image->shared->format == kJpeg) return kUnsupported;
    *out = static_cast<int32_t>(at.row);
    return kOk;
}
SYSV int image_plane_data(const AImage* image, int index, uint8_t** data, int* length) {
    if (!length) return kInvalidParameter;
    AndroDosImagePlaneAt at{};
    if (const int r = plane_of(image, index, data, &at)) return r;
    *data = image->picture->bytes.data() + at.start;
    *length = static_cast<int>(at.size);
    return kOk;
}
// The picture's buffer, which the image owns.
SYSV int image_buffer(const AImage* image, AHardwareBuffer** out) {
    if (out) *out = nullptr;
    if (const int r = image_check(image, out)) return r;
    const auto* f = buffers();
    if (!f) return kUnsupported;
    Picture& p = *image->picture;
    const int hal = image->shared->hal == HAL_PIXEL_FORMAT_IMPLEMENTATION_DEFINED ? static_cast<int>(HAL_PIXEL_FORMAT_RGBA_8888) : image->shared->hal;
    const bool blob = hal == HAL_PIXEL_FORMAT_BLOB;
    if (blob && p.buffer) { f->release(p.buffer); p.buffer = nullptr; }  // each file has its own length
    if (!p.buffer) {
        const Desc desc{blob ? static_cast<uint32_t>(p.bytes.size()) : static_cast<uint32_t>(p.width), blob ? 1 : static_cast<uint32_t>(p.height), 1,
                        static_cast<uint32_t>(hal), image->shared->usage | kCpuOften | kCpuWriteOften, 0, 0, 0};
        if (f->allocate(&desc, &p.buffer) != 0) { p.buffer = nullptr; return kUnknown; }
        p.buffer_width = p.width; p.buffer_height = p.height; p.filled = false;
    }
    if (!p.filled) {
        Planes to{};
        if (f->lock_planes(p.buffer, kCpuWriteOften, -1, nullptr, &to) != 0) return kUnknown;
        for (uint32_t i = 0; i < to.count; ++i) {
            AndroDosImagePlaneAt at{};
            if (!AndroDosImagePlane(hal, p.width, p.height, p.bytes.size(), static_cast<int>(i), &at)) break;
            auto* target = static_cast<uint8_t*>(to.planes[i].data);
            const uint8_t* source = p.bytes.data() + at.start;
            if (blob) { std::memcpy(target, source, at.size); break; }
            const int width = i ? p.width / 2 : p.width, height = i ? p.height / 2 : p.height;
            for (int y = 0; y < height; ++y, target += to.planes[i].row_stride, source += at.row) {
                if (!i) { std::memcpy(target, source, static_cast<size_t>(width) * at.pixel); continue; }
                for (int x = 0; x < width; ++x) target[static_cast<size_t>(x) * to.planes[i].pixel_stride] = source[static_cast<size_t>(x) * at.pixel];
            }
        }
        f->unlock(p.buffer, nullptr);
        p.filled = true;
    }
    *out = p.buffer;
    return kOk;
}

#define ENTRY(name, function) {name, reinterpret_cast<void*>(&function)}
const struct { const char* name; void* address; } kEntries[] = {
    ENTRY("AImageReader_new", reader_new), ENTRY("AImageReader_newWithUsage", reader_new_usage), ENTRY("AImageReader_newWithDataSpace", reader_new_space),
    ENTRY("AImageReader_delete", reader_delete), ENTRY("AImageReader_getWindow", reader_window), ENTRY("AImageReader_getWidth", reader_get<&Shared::width>),
    ENTRY("AImageReader_getHeight", reader_get<&Shared::height>), ENTRY("AImageReader_getFormat", reader_get<&Shared::format>),
    ENTRY("AImageReader_getMaxImages", reader_get<&Shared::most>), ENTRY("AImageReader_acquireNextImage", reader_next),
    ENTRY("AImageReader_acquireLatestImage", reader_latest), ENTRY("AImageReader_acquireNextImageAsync", reader_next_async),
    ENTRY("AImageReader_acquireLatestImageAsync", reader_latest_async), ENTRY("AImageReader_setImageListener", reader_listen),
    ENTRY("AImageReader_setBufferRemovedListener", reader_listen_removed),
    ENTRY("AImage_delete", image_delete), ENTRY("AImage_deleteAsync", image_delete_async), ENTRY("AImage_getWidth", image_width),
    ENTRY("AImage_getHeight", image_height), ENTRY("AImage_getFormat", image_format), ENTRY("AImage_getTimestamp", image_time),
    ENTRY("AImage_getDataSpace", image_space), ENTRY("AImage_getCropRect", image_crop), ENTRY("AImage_getNumberOfPlanes", image_planes),
    ENTRY("AImage_getPlanePixelStride", image_pixel_stride), ENTRY("AImage_getPlaneRowStride", image_row_stride), ENTRY("AImage_getPlaneData", image_plane_data),
    ENTRY("AImage_getHardwareBuffer", image_buffer),
};
}  // namespace

extern "C" __declspec(dllexport) void* AndroDosNdkMediaLibrarySymbol(const char* name) {
    if (!name) return nullptr;
    for (const auto& entry : kEntries) if (std::strcmp(entry.name, name) == 0) return entry.address;
#if defined(ANDRODOS_MEDIA_CODEC)
    return AndroDosNdkMediaSymbol(name);
#else
    return nullptr;
#endif
}
