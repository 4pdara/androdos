// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// See video_input.h.
#include "encoder/video_input.h"
#include <windows.h>
#include <jni.h>
#include <system/graphics.h>
#include <libyuv.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <new>
#include "framework_gpu.h"
#include "image_reader.h"
#include "../../../../../engine/src/camera_frame.h"

namespace android {
namespace {

constexpr size_t kMost = 4;                              // pictures that wait
constexpr auto kPatience = std::chrono::seconds(5);      // of a producer, for an encoder that stands still

const AndroDosNativeWindowBridge* window_bridge() {
    static const AndroDosNativeWindowBridge* bridge = []() -> const AndroDosNativeWindowBridge* {
        const HMODULE vm = GetModuleHandleW(L"AndroDosArtVm.dll");
        using Get = const AndroDosNativeWindowBridge* (*)();
        const auto get = vm ? reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(vm, "AndroDosArtVmNativeWindowBridge"))) : nullptr;
        return get ? get() : nullptr;
    }();
    return bridge;
}

// ---- Colours. A matrix is its share of red and of blue in the luma. The
// pictures of an encoder have the limited range (16 to 235, 16 to 240); the
// camera's are BT.601 in the full range.
struct Matrix { double red, blue; };
constexpr Matrix matrix_of(bool bt709) { return bt709 ? Matrix{0.2126, 0.0722} : Matrix{0.299, 0.114}; }
int fixed(double value) { return static_cast<int>(std::lround(value * 65536)); }
uint8_t byte(int value) { return static_cast<uint8_t>(value < 0 ? 0 : value > 255 ? 255 : value); }

void bgra_to_nv12(const uint8_t* bgra, int stride, int width, int height, bool bt709, uint8_t* out) {
    const Matrix m = matrix_of(bt709);
    const double luma = 219.0 / 255, chroma = 224.0 / 255, green = 1 - m.red - m.blue;
    const int yr = fixed(luma * m.red), yg = fixed(luma * green), yb = fixed(luma * m.blue);
    const double cb = chroma / (2 * (1 - m.blue)), cr = chroma / (2 * (1 - m.red));
    // Of the sum of four pixels.
    const int ur = fixed(-cb * m.red / 4), ug = fixed(-cb * green / 4), ub = -ur - ug;
    const int vg = fixed(-cr * green / 4), vb = fixed(-cr * m.blue / 4), vr = -vg - vb;
    uint8_t* uv = out + static_cast<size_t>(width) * height;
    for (int y = 0; y < height; ++y) {
        const uint8_t* row = bgra + static_cast<size_t>(y) * stride;
        uint8_t* to = out + static_cast<size_t>(y) * width;
        for (int x = 0; x < width; ++x) to[x] = static_cast<uint8_t>((yb * row[4 * x] + yg * row[4 * x + 1] + yr * row[4 * x + 2] + (16 << 16) + 32768) >> 16);
    }
    for (int y = 0; y < height / 2; ++y) {
        const uint8_t *a = bgra + static_cast<size_t>(2 * y) * stride, *b = a + stride;
        for (int x = 0; x < width / 2; ++x, a += 8, b += 8, uv += 2) {
            const int blue = a[0] + a[4] + b[0] + b[4], greens = a[1] + a[5] + b[1] + b[5], red = a[2] + a[6] + b[2] + b[6];
            uv[0] = byte((ub * blue + ug * greens + ur * red + (128 << 16) + 32768) >> 16);
            uv[1] = byte((vb * blue + vg * greens + vr * red + (128 << 16) + 32768) >> 16);
        }
    }
}

// The camera's NV21: through the colours it stands for, in one linear step.
void nv21_to_nv12(const uint8_t* nv21, int width, int height, bool bt709, uint8_t* out) {
    const Matrix m = matrix_of(bt709);
    // Red, green and blue above the grey of the same luma, per step of Cb and Cr.
    constexpr double kRedCr = 1.402, kGreenCb = -0.344136, kGreenCr = -0.714136, kBlueCb = 1.772;
    const double green = 1 - m.red - m.blue;
    const double lumaCb = green * kGreenCb + m.blue * kBlueCb, lumaCr = m.red * kRedCr + green * kGreenCr;
    const double luma = 219.0 / 255, chroma = 224.0 / 255;
    const int yy = fixed(luma), yu = fixed(luma * lumaCb), yv = fixed(luma * lumaCr);
    const double cb = chroma / (2 * (1 - m.blue)), cr = chroma / (2 * (1 - m.red));
    const int uu = fixed(cb * (kBlueCb - lumaCb)), uv = fixed(-cb * lumaCr), vu = fixed(-cr * lumaCb), vv = fixed(cr * (kRedCr - lumaCr));
    const size_t row = static_cast<size_t>(width);
    const uint8_t* in = nv21 + row * height;
    uint8_t* to = out + row * height;
    for (int y = 0; y < height; y += 2) {
        const uint8_t *a = nv21 + row * y, *b = a + row;
        uint8_t *c = out + row * y, *d = c + row;
        for (int x = 0; x < width; x += 2, in += 2, to += 2) {
            const int v = in[0] - 128, u = in[1] - 128, add = yu * u + yv * v + (16 << 16) + 32768;
            c[x] = byte((yy * a[x] + add) >> 16);
            c[x + 1] = byte((yy * a[x + 1] + add) >> 16);
            d[x] = byte((yy * b[x] + add) >> 16);
            d[x + 1] = byte((yy * b[x + 1] + add) >> 16);
            to[0] = byte((uu * u + uv * v + (128 << 16) + 32768) >> 16);
            to[1] = byte((vu * u + vv * v + (128 << 16) + 32768) >> 16);
        }
    }
}

}  // namespace

struct VideoInput::State {
    mutable std::mutex lock;
    std::condition_variable room, arrived;
    int surfaceWidth = 0, surfaceHeight = 0;  // before an encoder is attached
    int width = 0, height = 0;
    bool bt709 = false, attached = false, suspended = false, ending = false, closed = false;
    int64_t last = INT64_MIN, shift = 0;
    std::deque<std::unique_ptr<VideoFrame>> waiting;
    std::vector<std::unique_ptr<VideoFrame>> spare;
    Counts counts;
    uint64_t use = 0;  // one per attach: a picture made for the one before is dropped

    // make(frame, width, height, bt709) fills nv12. 1: taken, or dropped as a
    // phone's encoder drops it; 0: refused.
    template <typename Make>
    int post(int64_t timeNs, bool wait, bool ordered, Make make) {
        std::unique_ptr<VideoFrame> frame;
        int w, h;
        bool hd;
        uint64_t now;
        int64_t shown;
        {
            std::unique_lock<std::mutex> guard(lock);
            if (closed) return 0;
            if (!attached || suspended || ending) return 1;
            now = use;
            const auto open = [&] { return waiting.size() < kMost || closed || !attached || ending || use != now; };
            if (wait) room.wait_for(guard, kPatience, open);
            if (closed) return 0;
            if (!attached || ending || use != now) return 1;
            if (waiting.size() >= kMost) {
                ++counts.refused;
                return 0;
            }
            if (ordered && timeNs <= last) {  // GraphicBufferSource: a frame that goes back in time
                ++counts.late;
                return 1;
            }
            last = timeNs;
            shown = timeNs + shift;
            if (!spare.empty()) {
                frame = std::move(spare.back());
                spare.pop_back();
            }
            w = width;
            h = height;
            hd = bt709;
        }
        try {
            if (!frame) frame = std::make_unique<VideoFrame>();
            frame->nv12.resize(static_cast<size_t>(w) * h * 3 / 2);
            frame->timeNs = shown;
            frame->slot = -1;
            if (!make(*frame, w, h, hd)) return 0;
        } catch (const std::bad_alloc&) {
            return 0;
        }
        std::lock_guard<std::mutex> guard(lock);
        if (closed) return 0;
        if (!attached || use != now) return 1;
        waiting.push_back(std::move(frame));
        ++counts.taken;
        arrived.notify_all();
        return 1;
    }
};

namespace {

class Taker final : public AndroDosPictureTaker {
public:
    explicit Taker(std::shared_ptr<VideoInput::State> state) : mState(std::move(state)) {}
    void format(AndroDosImageFormat* out) override {
        std::lock_guard<std::mutex> guard(mState->lock);
        *out = {mState->surfaceWidth, mState->surfaceHeight, HAL_PIXEL_FORMAT_IMPLEMENTATION_DEFINED, 0, 0x10000u};  // GRALLOC_USAGE_HW_VIDEO_ENCODER
    }
    int nv21(JNIEnv*, const uint8_t* pixels, int width, int height, int64_t timeNs) override {
        return mState->post(timeNs, false, true, [&](VideoFrame& frame, int w, int h, bool hd) {
            const uint8_t* from = pixels;
            std::vector<uint8_t> scaled;
            if (w != width || h != height) {
                scaled.resize(androdos::camera::nv21_bytes(static_cast<uint32_t>(w), static_cast<uint32_t>(h)));
                androdos::camera::nv21_scaled(pixels, static_cast<uint32_t>(width), static_cast<uint32_t>(height), scaled.data(), static_cast<uint32_t>(w),
                                              static_cast<uint32_t>(h));
                from = scaled.data();
            }
            nv21_to_nv12(from, w, h, hd, frame.nv12.data());
            return true;
        });
    }
    int jpeg(JNIEnv*, const uint8_t*, size_t, int64_t) override { return 0; }
    bool waits() const override { return true; }
    int bgra(const uint32_t* pixels, int width, int height, int64_t timeNs) {
        return mState->post(timeNs, true, true, [&](VideoFrame& frame, int w, int h, bool hd) {
            const uint8_t* from = reinterpret_cast<const uint8_t*>(pixels);
            std::vector<uint8_t> scaled;
            if (w != width || h != height) {
                scaled.resize(static_cast<size_t>(w) * h * 4);
                if (libyuv::ARGBScale(from, width * 4, width, height, scaled.data(), w * 4, w, h, libyuv::kFilterBox) != 0) return false;
                from = scaled.data();
            }
            bgra_to_nv12(from, w * 4, w, h, hd, frame.nv12.data());
            return true;
        });
    }

private:
    const std::shared_ptr<VideoInput::State> mState;
};

int sink_picture(void* context, JNIEnv*, const uint32_t* bgra, int width, int height, int64_t timeNs) {
    return static_cast<Taker*>(static_cast<AndroDosPictureTaker*>(context))->bgra(bgra, width, height, AndroDosPictureTime(timeNs));
}
void sink_release(void* context) { delete static_cast<AndroDosPictureTaker*>(context); }
const AndroDosImageSink kSink{sink_picture, sink_release};

}  // namespace

VideoInput::VideoInput() : mState(std::make_shared<State>()) {}

sp<VideoInput> VideoInput::WithSurface(int width, int height) {
    const AndroDosNativeWindowBridge* bridge = window_bridge();
    if (!bridge) return nullptr;
    sp<VideoInput> input = new VideoInput();
    input->mState->surfaceWidth = width;
    input->mState->surfaceHeight = height;
    AndroDosPictureTaker* taker = new Taker(input->mState);
    input->mQueue = bridge->image_create(&kSink, taker, width, height, HAL_PIXEL_FORMAT_IMPLEMENTATION_DEFINED);
    if (!input->mQueue) {
        delete taker;
        return nullptr;
    }
    return input;
}
sp<VideoInput> VideoInput::WithoutSurface() { return new VideoInput(); }

VideoInput::~VideoInput() {
    abandon();
    if (mQueue) window_bridge()->release(mQueue);
}

bool VideoInput::attach(int width, int height, bool bt709) {
    {
        std::lock_guard<std::mutex> guard(mState->lock);
        if (mState->attached || mState->closed) return false;
        mState->attached = true;
        mState->suspended = mState->ending = false;
        mState->width = mState->surfaceWidth = width;
        mState->height = mState->surfaceHeight = height;
        mState->bt709 = bt709;
        mState->last = INT64_MIN;
        mState->shift = 0;
        mState->waiting.clear();
        mState->spare.clear();
        mState->counts = {};
        ++mState->use;
    }
    if (mQueue) window_bridge()->texture_size(mQueue, width, height);
    return true;
}
void VideoInput::detach() {
    std::lock_guard<std::mutex> guard(mState->lock);
    mState->attached = false;
    mState->waiting.clear();
    mState->spare.clear();
    mState->room.notify_all();
    mState->arrived.notify_all();
}
std::unique_ptr<VideoFrame> VideoInput::take(int milliseconds) {
    std::unique_lock<std::mutex> guard(mState->lock);
    mState->arrived.wait_for(guard, std::chrono::milliseconds(milliseconds), [this] { return !mState->waiting.empty() || mState->ending || !mState->attached; });
    if (mState->waiting.empty()) return nullptr;
    std::unique_ptr<VideoFrame> frame = std::move(mState->waiting.front());
    mState->waiting.pop_front();
    mState->room.notify_one();
    return frame;
}
void VideoInput::recycle(std::unique_ptr<VideoFrame> frame) {
    std::lock_guard<std::mutex> guard(mState->lock);
    if (frame && mState->attached && mState->spare.size() < 2) mState->spare.push_back(std::move(frame));
}
void VideoInput::suspend(bool on) {
    std::lock_guard<std::mutex> guard(mState->lock);
    mState->suspended = on;
}
void VideoInput::resume(int64_t fromNs, int64_t shiftNs) {
    std::lock_guard<std::mutex> guard(mState->lock);
    mState->suspended = false;
    mState->last = std::max(mState->last, fromNs - 1);
    mState->shift = shiftNs;
}
void VideoInput::discard() {
    std::lock_guard<std::mutex> guard(mState->lock);
    mState->waiting.clear();
    mState->ending = false;
    mState->last = INT64_MIN;
    mState->room.notify_all();
}
void VideoInput::end() {
    std::lock_guard<std::mutex> guard(mState->lock);
    mState->ending = true;
    mState->room.notify_all();
    mState->arrived.notify_all();
}
bool VideoInput::ended() const {
    std::lock_guard<std::mutex> guard(mState->lock);
    return mState->ending && mState->waiting.empty();
}
void VideoInput::abandon() {
    {
        std::lock_guard<std::mutex> guard(mState->lock);
        mState->closed = true;
        mState->attached = false;
        mState->waiting.clear();
        mState->spare.clear();
        mState->room.notify_all();
        mState->arrived.notify_all();
    }
    if (mQueue) window_bridge()->texture_abandon(mQueue);
}
bool VideoInput::push(const Planes& p, int64_t timeNs, int slot) {
    // The client has no more buffers than there are places: it never waits here for long.
    return mState->post(timeNs, true, false, [&](VideoFrame& frame, int w, int h, bool) {
        frame.slot = slot;
        uint8_t* y = frame.nv12.data();
        uint8_t* uv = y + static_cast<size_t>(w) * h;
        for (int row = 0; row < h; ++row) std::memcpy(y + static_cast<size_t>(row) * w, p.y + static_cast<ptrdiff_t>(row) * p.yStride, static_cast<size_t>(w));
        for (int row = 0; row < h / 2; ++row) {
            const uint8_t *u = p.u + static_cast<ptrdiff_t>(row) * p.chromaStride, *v = p.v + static_cast<ptrdiff_t>(row) * p.chromaStride;
            for (int x = 0; x < w / 2; ++x) {
                *uv++ = u[static_cast<ptrdiff_t>(x) * p.chromaStep];
                *uv++ = v[static_cast<ptrdiff_t>(x) * p.chromaStep];
            }
        }
        return true;
    }) == 1;
}
VideoInput::Counts VideoInput::counts() const {
    std::lock_guard<std::mutex> guard(mState->lock);
    return mState->counts;
}

}  // namespace android
