// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The camera's pictures between the engine and the app
// (art/framework/CAMERA-HOST.md): the shared ring's layout, the request line,
// and the conversions of pictures. Used by the engine (camera.cpp, writes)
// and by the app's process (art/framework/windows/camera_host.cpp, reads).
// Portable: engine/tests/camera_tests.cpp runs it anywhere.
//
// The ring is one section the engine makes at the first open. The app maps it
// for reading only, so nothing in it ever comes from the app. Pictures in it
// are NV21 (a Y plane, then V and U in turn at half size), full range BT.601,
// as Android's cameras give them (JFIF).
#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace androdos::camera {

constexpr uint32_t kMagic = 0x52434441;  // "ADCR"
constexpr uint32_t kSlots = 4;
constexpr uint32_t kMostWidth = 1920, kMostHeight = 1080, kLeast = 16;
constexpr size_t kSlotBytes = static_cast<size_t>(kMostWidth) * kMostHeight * 3 / 2;
constexpr size_t kHeaderBytes = 4096;
constexpr size_t kRingBytes = kHeaderBytes + kSlots * kSlotBytes;

enum State : uint32_t { kClosed = 0, kStreaming = 1, kLost = 2 };

struct Slot {
    std::atomic<uint64_t> number;  // the picture in the slot; 0 while it is written
    int64_t time_ns;               // CLOCK_MONOTONIC of the app's C runtime (QueryPerformanceCounter)
    uint32_t width, height;
};
struct Header {
    uint32_t magic, slots;
    std::atomic<uint64_t> newest;  // counts through the whole run, also over closing and opening
    std::atomic<uint32_t> state;
    uint32_t reserved;
    Slot slot[kSlots];
};
static_assert(sizeof(Header) <= kHeaderBytes && std::atomic<uint64_t>::is_always_lock_free);

// A picture's size: even, and not larger than a slot. (Also a portrait one.)
constexpr bool valid_size(int64_t width, int64_t height) {
    return width >= kLeast && height >= kLeast && width % 2 == 0 && height % 2 == 0 &&
           std::max(width, height) <= kMostWidth && std::min(width, height) <= kMostHeight;
}
constexpr size_t nv21_bytes(uint32_t width, uint32_t height) { return static_cast<size_t>(width) * height * 3 / 2; }

inline uint8_t* slot_pixels(void* ring, uint64_t number) {
    return static_cast<uint8_t*>(ring) + kHeaderBytes + static_cast<size_t>((number - 1) % kSlots) * kSlotBytes;
}

// The engine's side: writes the next picture. fill(uint8_t* nv21) makes it in place.
template <typename Fill>
uint64_t publish(void* ring, uint32_t width, uint32_t height, int64_t time_ns, Fill fill) {
    if (!valid_size(width, height)) return 0;
    auto* header = static_cast<Header*>(ring);
    const uint64_t number = header->newest.load(std::memory_order_relaxed) + 1;
    Slot& slot = header->slot[(number - 1) % kSlots];
    slot.number.store(0, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    fill(slot_pixels(ring, number));
    slot.time_ns = time_ns;
    slot.width = width;
    slot.height = height;
    slot.number.store(number, std::memory_order_release);
    header->newest.store(number, std::memory_order_release);
    return number;
}

struct Picture {
    uint64_t number = 0;
    int64_t time_ns = 0;
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> nv21;
};
// The app's side: the newest picture above after; false if there is none. The
// writer never waits, so a picture overwritten while it is copied is taken again.
inline bool take(const void* ring, uint64_t after, Picture& out) {
    const auto* header = static_cast<const Header*>(ring);
    if (header->magic != kMagic || header->slots != kSlots) return false;
    for (int attempt = 0; attempt < 8; ++attempt) {
        const uint64_t number = header->newest.load(std::memory_order_acquire);
        if (number == 0 || number <= after) return false;
        const Slot& slot = header->slot[(number - 1) % kSlots];
        if (slot.number.load(std::memory_order_acquire) != number) continue;
        const uint32_t width = slot.width, height = slot.height;
        const int64_t time_ns = slot.time_ns;
        if (!valid_size(width, height)) return false;
        out.nv21.resize(nv21_bytes(width, height));
        std::memcpy(out.nv21.data(), slot_pixels(const_cast<void*>(ring), number), out.nv21.size());
        std::atomic_thread_fence(std::memory_order_acquire);
        if (slot.number.load(std::memory_order_relaxed) != number) continue;
        out.number = number;
        out.time_ns = time_ns;
        out.width = width;
        out.height = height;
        return true;
    }
    return false;
}

// ---- The request line: "open <width> <height> <fps>".

struct Open {
    uint32_t width = 0, height = 0, fps = 0;
};
inline bool parse_open(const std::string& line, Open& open) {
    if (line.size() > 64 || line.rfind("open ", 0) != 0) return false;
    uint32_t values[3] = {};
    size_t at = 5;
    for (int i = 0; i < 3; ++i) {
        size_t digits = 0;
        for (; at < line.size() && line[at] >= '0' && line[at] <= '9' && digits < 4; ++at, ++digits)
            values[i] = values[i] * 10 + static_cast<uint32_t>(line[at] - '0');
        if (digits == 0) return false;
        if (i < 2 && (at >= line.size() || line[at++] != ' ')) return false;
    }
    if (at != line.size() || !valid_size(values[0], values[1]) || values[2] < 1 || values[2] > 60) return false;
    open = {values[0], values[1], values[2]};
    return true;
}

// How well one of the webcam's own formats serves a request: lower is better.
// A picture at least as large as asked for is preferred (the smallest such),
// then one that is not slower than 20 pictures a second.
inline double format_cost(uint32_t width, uint32_t height, double fps, const Open& want) {
    const double asked = static_cast<double>(want.width) * want.height, given = static_cast<double>(width) * height;
    if (given <= 0 || fps <= 0) return 1e12;
    double cost = width >= want.width && height >= want.height ? given / asked : 10 + asked / given;
    const double enough = std::min(20.0, static_cast<double>(want.fps));
    if (fps < enough - 0.5) cost += 100 * (enough - fps) / enough;
    if (fps > want.fps + 0.5) cost += 0.01 * (fps - want.fps);
    return cost;
}

// ---- Pictures.

// The middle of a w x h picture that has the shape of ow x oh, as Android cuts a stream from the sensor.
struct Cut { double x = 0, y = 0, width = 0, height = 0; };
inline Cut middle(uint32_t w, uint32_t h, uint32_t ow, uint32_t oh) {
    Cut cut{0, 0, static_cast<double>(w), static_cast<double>(h)};
    if (static_cast<uint64_t>(w) * oh > static_cast<uint64_t>(h) * ow) cut.width = static_cast<double>(h) * ow / oh;
    else cut.height = static_cast<double>(w) * oh / ow;
    cut.x = (w - cut.width) / 2;
    cut.y = (h - cut.height) / 2;
    return cut;
}
// For each output column or row: the first of two samples and the weight of the second, of 256.
struct Step { uint32_t from, to, weight; };
inline std::vector<Step> steps(double start, double length, uint32_t count, uint32_t limit) {
    std::vector<Step> out(count);
    for (uint32_t i = 0; i < count; ++i) {
        const double at = std::clamp(start + (i + 0.5) * length / count - 0.5, 0.0, static_cast<double>(limit - 1));
        const uint32_t from = static_cast<uint32_t>(at);
        out[i] = {from, std::min(from + 1, limit - 1), static_cast<uint32_t>((at - from) * 256)};
    }
    return out;
}
inline uint32_t mix(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t x, uint32_t y) {
    return ((a * (256 - x) + b * x) * (256 - y) + (c * (256 - x) + d * x) * y + 32768) >> 16;
}
inline uint8_t to_byte(int32_t value) { return static_cast<uint8_t>(value < 0 ? 0 : value > 255 ? 255 : value); }

// A webcam's picture (32-bit B, G, R, x; the pitch may be negative) as NV21 of ow x oh.
inline void bgrx_to_nv21(const uint8_t* top, ptrdiff_t pitch, uint32_t w, uint32_t h, uint8_t* out, uint32_t ow, uint32_t oh) {
    const Cut cut = middle(w, h, ow, oh);
    const auto columns = steps(cut.x, cut.width, ow, w), rows = steps(cut.y, cut.height, oh, h);
    std::vector<int32_t> sums(static_cast<size_t>(ow) / 2 * 3);
    uint8_t* chroma = out + static_cast<size_t>(ow) * oh;
    for (uint32_t y = 0; y < oh; ++y) {
        const uint8_t* above = top + static_cast<ptrdiff_t>(rows[y].from) * pitch;
        const uint8_t* below = top + static_cast<ptrdiff_t>(rows[y].to) * pitch;
        const uint32_t wy = rows[y].weight;
        uint8_t* luma = out + static_cast<size_t>(y) * ow;
        if (y % 2 == 0) std::fill(sums.begin(), sums.end(), 0);
        for (uint32_t x = 0; x < ow; ++x) {
            const Step& c = columns[x];
            const uint8_t *p = above + static_cast<size_t>(c.from) * 4, *q = below + static_cast<size_t>(c.from) * 4;
            int32_t rgb[3];
            if (c.weight == 0 && wy == 0) {
                for (int i = 0; i < 3; ++i) rgb[i] = p[2 - i];
            } else {
                const uint8_t *pn = above + static_cast<size_t>(c.to) * 4, *qn = below + static_cast<size_t>(c.to) * 4;
                for (int i = 0; i < 3; ++i) rgb[i] = static_cast<int32_t>(mix(p[2 - i], pn[2 - i], q[2 - i], qn[2 - i], c.weight, wy));
            }
            luma[x] = static_cast<uint8_t>((19595 * rgb[0] + 38470 * rgb[1] + 7471 * rgb[2] + 32768) >> 16);
            int32_t* sum = &sums[static_cast<size_t>(x) / 2 * 3];
            for (int i = 0; i < 3; ++i) sum[i] += rgb[i];
        }
        if (y % 2 == 0) continue;
        uint8_t* vu = chroma + static_cast<size_t>(y) / 2 * ow;
        for (uint32_t x = 0; x < ow / 2; ++x) {
            const int32_t r = sums[static_cast<size_t>(x) * 3], g = sums[static_cast<size_t>(x) * 3 + 1], b = sums[static_cast<size_t>(x) * 3 + 2];
            vu[2 * x] = to_byte((32768 * r - 27439 * g - 5329 * b + (128 << 18) + (1 << 17)) >> 18);
            vu[2 * x + 1] = to_byte((-11059 * r - 21709 * g + 32768 * b + (128 << 18) + (1 << 17)) >> 18);
        }
    }
}

// The middle of an NV21 picture, at another size.
inline void nv21_scaled(const uint8_t* in, uint32_t w, uint32_t h, uint8_t* out, uint32_t ow, uint32_t oh) {
    if (w == ow && h == oh) { std::memcpy(out, in, nv21_bytes(w, h)); return; }
    const Cut cut = middle(w, h, ow, oh);
    const auto columns = steps(cut.x, cut.width, ow, w), rows = steps(cut.y, cut.height, oh, h);
    for (uint32_t y = 0; y < oh; ++y) {
        const uint8_t *above = in + static_cast<size_t>(rows[y].from) * w, *below = in + static_cast<size_t>(rows[y].to) * w;
        for (uint32_t x = 0; x < ow; ++x)
            out[static_cast<size_t>(y) * ow + x] = static_cast<uint8_t>(mix(above[columns[x].from], above[columns[x].to], below[columns[x].from],
                                                                            below[columns[x].to], columns[x].weight, rows[y].weight));
    }
    const uint8_t* vu = in + static_cast<size_t>(w) * h;
    uint8_t* target = out + static_cast<size_t>(ow) * oh;
    const auto halves = steps(cut.x / 2, cut.width / 2, ow / 2, w / 2), lines = steps(cut.y / 2, cut.height / 2, oh / 2, h / 2);
    for (uint32_t y = 0; y < oh / 2; ++y) {
        const uint8_t *above = vu + static_cast<size_t>(lines[y].from) * w, *below = vu + static_cast<size_t>(lines[y].to) * w;
        for (uint32_t x = 0; x < ow / 2; ++x)
            for (uint32_t i = 0; i < 2; ++i)
                *target++ = static_cast<uint8_t>(mix(above[halves[x].from * 2 + i], above[halves[x].to * 2 + i], below[halves[x].from * 2 + i],
                                                     below[halves[x].to * 2 + i], halves[x].weight, lines[y].weight));
    }
}

// The size a picture has once it is turned by degrees (0, 90, 180, 270).
inline bool sideways(int degrees) { return degrees == 90 || degrees == 270; }

// A part of an NV21 picture as 32-bit pixels, mirrored (left to right) first if
// asked, then turned clockwise, and scaled: ow x oh is the size of the result,
// after turning. blue_first: B, G, R, A in memory (Windows; a Java colour),
// else R, G, B, A (Android).
inline void nv21_to_pixels(const uint8_t* in, uint32_t w, uint32_t h, const Cut& cut, uint32_t* out, uint32_t ow, uint32_t oh, int degrees, bool mirror,
                           bool blue_first) {
    const uint32_t pw = sideways(degrees) ? oh : ow, ph = sideways(degrees) ? ow : oh;  // before turning
    const auto columns = steps(cut.x, cut.width, pw, w), rows = steps(cut.y, cut.height, ph, h);
    const uint8_t* vu = in + static_cast<size_t>(w) * h;
    for (uint32_t y = 0; y < oh; ++y)
        for (uint32_t x = 0; x < ow; ++x) {
            uint32_t px = x, py = y;
            if (degrees == 90) { px = y; py = ph - 1 - x; }
            else if (degrees == 180) { px = pw - 1 - x; py = ph - 1 - y; }
            else if (degrees == 270) { px = pw - 1 - y; py = x; }
            if (mirror) px = pw - 1 - px;
            const Step &c = columns[px], &r = rows[py];
            const uint8_t *above = in + static_cast<size_t>(r.from) * w, *below = in + static_cast<size_t>(r.to) * w;
            const uint32_t bright = c.weight == 0 && r.weight == 0 ? above[c.from] : mix(above[c.from], above[c.to], below[c.from], below[c.to], c.weight, r.weight);
            const uint8_t* chroma = vu + static_cast<size_t>((r.weight < 128 ? r.from : r.to) / 2) * w + ((c.weight < 128 ? c.from : c.to) & ~1u);
            const int32_t luma = static_cast<int32_t>(bright << 16) + 32768, v = chroma[0] - 128, u = chroma[1] - 128;
            const uint32_t red = to_byte((luma + 91881 * v) >> 16), green = to_byte((luma - 22554 * u - 46802 * v) >> 16), blue = to_byte((luma + 116130 * u) >> 16);
            *out++ = 0xFF000000u | (blue_first ? (red << 16) | (green << 8) | blue : (blue << 16) | (green << 8) | red);
        }
}

// ---- A picture of the user's in the webcam's place: DATA_ROOT\APP_ID\camera-picture.bin, which the manager writes
// (src/AndroDos.Core/CameraPicture.cs) and the app cannot. "ADCP", the width and the height as 32-bit little-endian numbers,
// then rows of B, G, R, x from the top.
constexpr uint32_t kStillMagic = 0x50434441;
constexpr uint32_t kMostStill = 1920;
constexpr size_t kStillHeader = 12, kMostStillBytes = kStillHeader + static_cast<size_t>(kMostStill) * kMostStill * 4;
struct Still { const uint8_t* pixels = nullptr; uint32_t width = 0, height = 0; };
inline bool parse_still(const uint8_t* data, size_t size, Still& still) {
    const auto number = [&](size_t at) { return static_cast<uint32_t>(data[at]) | static_cast<uint32_t>(data[at + 1]) << 8 | static_cast<uint32_t>(data[at + 2]) << 16 | static_cast<uint32_t>(data[at + 3]) << 24; };
    if (size < kStillHeader || number(0) != kStillMagic) return false;
    const uint32_t width = number(4), height = number(8);
    if (!width || !height || width > kMostStill || height > kMostStill || size != kStillHeader + static_cast<size_t>(width) * height * 4) return false;
    still = {data + kStillHeader, width, height};
    return true;
}
// The whole picture in ow x oh (32-bit B, G, R, x), nothing cut away: a code to be scanned may fill it. What is left on two
// sides has the average colour of the picture's edge, so a code keeps its light margin.
inline std::vector<uint8_t> whole_still(const Still& still, uint32_t ow, uint32_t oh) {
    const uint32_t w = still.width, h = still.height;
    uint64_t edge[3] = {}, count = 0;
    const auto add = [&](uint32_t x, uint32_t y) {
        for (int i = 0; i < 3; ++i) edge[i] += still.pixels[(static_cast<size_t>(y) * w + x) * 4 + static_cast<size_t>(i)];
        ++count;
    };
    for (uint32_t x = 0; x < w; ++x) { add(x, 0); add(x, h - 1); }
    for (uint32_t y = 0; y < h; ++y) { add(0, y); add(w - 1, y); }
    std::vector<uint8_t> out(static_cast<size_t>(ow) * oh * 4, 255);
    for (size_t i = 0; i < out.size(); ++i)
        if (i % 4 != 3) out[i] = static_cast<uint8_t>(edge[i % 4] / count);
    const double scale = std::min(static_cast<double>(ow) / w, static_cast<double>(oh) / h);
    const uint32_t iw = std::clamp<uint32_t>(static_cast<uint32_t>(w * scale + 0.5), 1, ow), ih = std::clamp<uint32_t>(static_cast<uint32_t>(h * scale + 0.5), 1, oh);
    const uint32_t left = (ow - iw) / 2, top = (oh - ih) / 2;
    const auto columns = steps(0, w, iw, w), rows = steps(0, h, ih, h);
    for (uint32_t y = 0; y < ih; ++y)
        for (uint32_t x = 0; x < iw; ++x) {
            uint8_t* target = &out[(static_cast<size_t>(top + y) * ow + left + x) * 4];
            const auto at = [&](uint32_t px, uint32_t py, int i) { return static_cast<uint32_t>(still.pixels[(static_cast<size_t>(py) * w + px) * 4 + static_cast<size_t>(i)]); };
            if (scale >= 1) {
                for (int i = 0; i < 3; ++i)
                    target[i] = static_cast<uint8_t>(mix(at(columns[x].from, rows[y].from, i), at(columns[x].to, rows[y].from, i), at(columns[x].from, rows[y].to, i),
                                                         at(columns[x].to, rows[y].to, i), columns[x].weight, rows[y].weight));
                continue;
            }
            // Smaller: the average of every pixel that falls here, so fine lines do not vanish.
            const uint32_t x0 = static_cast<uint32_t>(static_cast<uint64_t>(x) * w / iw), x1 = std::max(x0 + 1, static_cast<uint32_t>(static_cast<uint64_t>(x + 1) * w / iw));
            const uint32_t y0 = static_cast<uint32_t>(static_cast<uint64_t>(y) * h / ih), y1 = std::max(y0 + 1, static_cast<uint32_t>(static_cast<uint64_t>(y + 1) * h / ih));
            for (int i = 0; i < 3; ++i) {
                uint64_t sum = 0;
                for (uint32_t py = y0; py < y1; ++py)
                    for (uint32_t px = x0; px < x1; ++px) sum += at(px, py, i);
                target[i] = static_cast<uint8_t>(sum / (static_cast<uint64_t>(x1 - x0) * (y1 - y0)));
            }
        }
    return out;
}

// A black picture: what an app gets while the user blocks the camera.
inline void black(uint8_t* nv21, uint32_t width, uint32_t height) {
    const size_t luma = static_cast<size_t>(width) * height;
    std::memset(nv21, 0, luma);
    std::memset(nv21 + luma, 128, luma / 2);
}

// ANDRODOS_CAMERA_TEST=1: a known moving picture. Quarters of red and green
// above blue and white, and a black square of an eighth of the height on the
// middle line that moves 8 pixels to the right with every picture. With
// ANDRODOS_CAMERA_TEST=2 the quarters are grey for the first fifth of every
// second of the performance counter, while the microphone's test tone is silent
// (microphone_protocol.h): what a recording's sound and pictures are compared by.
inline bool test_beat(int64_t time_ns) { return time_ns % 1000000000 < 200000000; }
struct Square { uint32_t x, y, side; };
inline Square test_square(uint32_t width, uint32_t height, uint64_t number) {
    const uint32_t side = height / 8 / 2 * 2;
    return {static_cast<uint32_t>(number * 8 % (width - side)), height / 2 - side / 2, side};
}
inline void test_picture(uint8_t* bgrx, uint32_t width, uint32_t height, uint64_t number, bool beat = false) {
    const Square square = test_square(width, height, number);
    for (uint32_t y = 0; y < height; ++y)
        for (uint32_t x = 0; x < width; ++x) {
            const bool black = x >= square.x && x < square.x + square.side && y >= square.y && y < square.y + square.side;
            const bool right = x >= width / 2, low = y >= height / 2;
            const uint32_t colour = black ? 0u : beat ? 0x808080u : low ? (right ? 0xFFFFFFu : 0x0000FFu) : (right ? 0x00FF00u : 0xFF0000u);
            uint8_t* p = bgrx + (static_cast<size_t>(y) * width + x) * 4;
            p[0] = static_cast<uint8_t>(colour);
            p[1] = static_cast<uint8_t>(colour >> 8);
            p[2] = static_cast<uint8_t>(colour >> 16);
            p[3] = 0xFF;
        }
}

}  // namespace androdos::camera
