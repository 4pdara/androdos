// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The arithmetic of RenderScript's intrinsics (renderscript.cpp), with no JNI
// and no Windows in it: tests/renderscript_intrinsics_test.cpp checks it on any
// machine. The formulas, the rounding and the edge rules are those of AOSP's
// processor driver (frameworks/rs cpu_ref, Copyright (C) The Android Open
// Source Project, Apache License 2.0), and where its plain C and its 64-bit ARM
// code differ in the last bit, those of the ARM code: that is what phones show
// (a fixed point blur keeps an even colour as it is; the C one does not).
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <system_error>
#include <thread>
#include <vector>
#if defined(__x86_64__)
#include <cpuid.h>
#endif

#define ADR_RS_INLINE inline __attribute__((always_inline))

namespace adr_rs {
// One 2D plane of U8 or F32 cells. A vector of three takes the room of four.
struct Image {
    uint8_t* data = nullptr;
    size_t stride = 0;
    int width = 0, height = 0;  // height is at least 1
    int vec = 1;
    bool real = false;  // F32, otherwise U8
    int stored() const { return vec == 3 ? 4 : vec; }
    size_t cell() const { return static_cast<size_t>(stored()) * (real ? 4 : 1); }
    template <class T = uint8_t> const T* row(int y) const { return reinterpret_cast<const T*>(data + stride * static_cast<size_t>(y)); }
    template <class T = uint8_t> T* line(int y) const { return reinterpret_cast<T*>(data + stride * static_cast<size_t>(y)); }
};
struct Area { int x1 = 0, x2 = 0, y1 = 0, y2 = 0; };

ADR_RS_INLINE uint8_t clamp8(int v) { return static_cast<uint8_t>(v < 0 ? 0 : v > 255 ? 255 : v); }
ADR_RS_INLINE uint8_t round8(float v) { v += 0.5f; return static_cast<uint8_t>(!(v > 0.f) ? 0.f : v > 255.f ? 255.f : v); }  // clamp, then cut
ADR_RS_INLINE int at(int v, int count) { return v < 0 ? 0 : v >= count ? count - 1 : v; }
// A coefficient as the 8.8 fixed point of the ARM code.
inline int fixed8(float v, bool symmetric) {
    const float scaled = v * 256.f + (symmetric && v < 0 ? -0.5f : 0.5f);
    return !(scaled > -32768.f) ? -32768 : scaled > 32767.f ? 32767 : static_cast<int>(scaled);
}

// ---- Running a kernel: rows y1..y2 in as many threads as the work is worth,
// each in the instruction set of this processor. A kernel is called once for a
// range of rows, so nothing is called for each pixel.
inline bool has_avx2() {
#if defined(__x86_64__)
    static const bool value = [] {
        unsigned a = 0, b = 0, c = 0, d = 0;
        if (!__get_cpuid(1, &a, &b, &c, &d) || !(c & (1u << 27)) || !(c & (1u << 28))) return false;  // OSXSAVE, AVX
        unsigned low = 0, high = 0;
        __asm__ volatile("xgetbv" : "=a"(low), "=d"(high) : "c"(0));
        return (low & 6) == 6 && __get_cpuid_count(7, 0, &a, &b, &c, &d) && (b & (1u << 5));
    }();
    return value;
#else
    return false;
#endif
}
template <class K> void rows_plain(const K& kernel, int y1, int y2) { kernel(y1, y2); }
#if defined(__x86_64__)
template <class K> __attribute__((target("avx2"))) void rows_avx2(const K& kernel, int y1, int y2) { kernel(y1, y2); }
template <class K> void rows(const K& kernel, int y1, int y2) { has_avx2() ? rows_avx2(kernel, y1, y2) : rows_plain(kernel, y1, y2); }
#else
template <class K> void rows(const K& kernel, int y1, int y2) { rows_plain(kernel, y1, y2); }
#endif
// Parts of y1..y2 in threads; `work` is the number of simple steps in all.
template <class F> void split(int y1, int y2, uint64_t work, const F& part) {
    constexpr uint64_t kWorth = 2'000'000;  // under this a thread costs more than it saves
    const int count = y2 - y1;
    if (count <= 0) return;
    const unsigned processors = std::thread::hardware_concurrency();
    const int threads = static_cast<int>(std::min<uint64_t>({work / kWorth + 1, processors ? processors : 1, 8, static_cast<uint64_t>(count)}));
    std::vector<std::thread> others;
    int done = y1;
    for (int i = 0; i + 1 < threads; ++i) {
        const int end = y1 + static_cast<int>(static_cast<int64_t>(count) * (i + 1) / threads);
        try { others.emplace_back([&part, done, end] { part(done, end); }); }
        catch (const std::system_error&) { break; }  // no thread to be had: the rest is done here
        done = end;
    }
    part(done, y2);
    for (auto& thread : others) thread.join();
}
template <class K> void launch(const Area& a, uint64_t steps, const K& kernel) {
    if (a.x1 >= a.x2) return;
    split(a.y1, a.y2, steps * static_cast<uint64_t>(a.x2 - a.x1) * static_cast<uint64_t>(std::max(a.y2 - a.y1, 0)), [&kernel](int from, int to) { rows(kernel, from, to); });
}

// ---- Blur: a Gaussian over radius cells to each side, edges repeated. U8 of
// one or four channels; down the columns with 7 bits of fraction, then along
// the rows.
struct BlurWeights {
    static constexpr int kMax = 25;
    int radius = 0;
    uint32_t fixed[kMax + 1] = {};
    explicit BlurWeights(float r) {
        if (!(r > 0.f)) r = 0.f;
        if (r > kMax) r = kMax;
        const float e = 2.718281828459045f, pi = 3.1415926535897932f;
        const float sigma = 0.4f * r + 0.6f;
        const float height = 1.f / (std::sqrt(2.f * pi) * sigma), slope = -1.f / (2.f * sigma * sigma);
        radius = static_cast<int>(static_cast<float>(std::ceil(r)) + 0.5f);
        float weight[2 * kMax + 1], total = 0.f;
        for (int i = -radius; i <= radius; ++i) {
            const float f = static_cast<float>(i);
            total += weight[i + radius] = height * std::pow(e, f * f * slope);
        }
        for (int i = 0; i <= radius; ++i) fixed[i] = static_cast<uint32_t>(weight[i + radius] * (1.f / total) * 65536.f + 0.5f);
        if (!radius) fixed[0] = 65535;
    }
};
template <int N> struct Blur {
    BlurWeights w; Image in, out; Area area;
    ADR_RS_INLINE void operator()(int y1, int y2) const {
        constexpr int kBlock = 2048;
        const int r = w.radius, left = std::max(area.x1 - r, 0), right = std::min(area.x2 + r, in.width);
        const int read = (right - left) * N, write = (area.x2 - area.x1) * N, before = (left - (area.x1 - r)) * N;
        std::vector<uint16_t> column(static_cast<size_t>(write + 2 * r * N));
        uint16_t* const tall = column.data();
        uint32_t sum[kBlock];
        for (int y = y1; y < y2; ++y) {
            for (int from = 0; from < read; from += kBlock) {
                const int n = std::min(kBlock, read - from);
                const uint8_t* middle = in.row(y) + left * N + from;
                for (int i = 0; i < n; ++i) sum[i] = middle[i] * w.fixed[0];
                for (int k = 1; k <= r; ++k) {
                    const uint8_t* a = in.row(std::max(y - k, 0)) + left * N + from;
                    const uint8_t* b = in.row(std::min(y + k, in.height - 1)) + left * N + from;
                    const uint16_t f = static_cast<uint16_t>(w.fixed[k]);
                    for (int i = 0; i < n; ++i) sum[i] += static_cast<uint32_t>(static_cast<uint16_t>(a[i] + b[i])) * f;
                }
                uint16_t* to = tall + before + from;
                for (int i = 0; i < n; ++i) to[i] = static_cast<uint16_t>((sum[i] + 256) >> 9);
            }
            for (int i = before - 1; i >= 0; --i) tall[i] = tall[i + N];
            for (int i = before + read; i < write + 2 * r * N; ++i) tall[i] = tall[i - N];
            uint8_t* result = out.line(y) + area.x1 * N;
            for (int from = 0; from < write; from += kBlock) {
                const int n = std::min(kBlock, write - from);
                const uint16_t* middle = tall + r * N + from;
                for (int i = 0; i < n; ++i) sum[i] = middle[i] * w.fixed[0];
                for (int k = 1; k <= r; ++k) {
                    const uint16_t *a = middle - k * N, *b = middle + k * N;
                    const uint16_t f = static_cast<uint16_t>(w.fixed[k]);
                    for (int i = 0; i < n; ++i) sum[i] += static_cast<uint32_t>(static_cast<uint16_t>(a[i] + b[i])) * f;
                }
                for (int i = 0; i < n; ++i) {
                    const uint32_t v = (((sum[i] + 32768) >> 16) + 64) >> 7;
                    result[from + i] = static_cast<uint8_t>(v > 255 ? 255 : v);
                }
            }
        }
    }
};
inline bool blur(float radius, const Image& in, const Image& out, const Area& a) {
    if (in.real || out.real || in.stored() != out.stored() || (in.stored() != 1 && in.stored() != 4)) return false;
    const BlurWeights w(radius);
    const uint64_t steps = static_cast<uint64_t>(in.stored() * (w.radius + 1)) / 2 + 1;
    if (in.stored() == 1) launch(a, steps, Blur<1>{w, in, out, a});
    else launch(a, steps, Blur<4>{w, in, out, a});
    return true;
}

// ---- Colour matrix, column by column: out[o] = sum of in[i] * m[i * 4 + o] + add[o].
struct Matrix { float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; float add[4] = {}; };
template <int I, int O> struct ColorMatrix8 {  // U8 to U8, in fixed point
    Image in, out; Area area; int m[16], add[4];
    ColorMatrix8(const Matrix& s, const Image& in, const Image& out, const Area& a) : in(in), out(out), area(a) {
        for (int i = 0; i < 16; ++i) m[i] = fixed8(s.m[i], false);
        for (int i = 0; i < 4; ++i) {
            const float v = s.add[i] * 65536.f + 0.5f;
            add[i] = !(v > -1e9f) ? -1'000'000'000 : v > 1e9f ? 1'000'000'000 : static_cast<int>(v);
        }
    }
    ADR_RS_INLINE void operator()(int y1, int y2) const {
        constexpr int IS = I == 3 ? 4 : I, OS = O == 3 ? 4 : O;
        for (int y = y1; y < y2; ++y) {
            const uint8_t* p = in.row(y) + area.x1 * IS;
            uint8_t* q = out.line(y) + area.x1 * OS;
            for (int x = area.x1; x < area.x2; ++x, p += IS, q += OS) {
                const int c0 = p[0], c1 = I > 1 ? p[I > 1] : 0, c2 = I > 2 ? p[I > 2 ? 2 : 0] : 0, c3 = I > 3 ? p[I > 3 ? 3 : 0] : 0;
                int v[4];
                for (int o = 0; o < 4; ++o) v[o] = (c0 * m[o] + c1 * m[4 + o] + c2 * m[8 + o] + c3 * m[12 + o] + add[o]) >> 8;
                for (int o = 0; o < O; ++o) q[o] = clamp8(v[o]);
                if (O == 3) q[OS - 1] = 0;
            }
        }
    }
};
template <class T, class U> struct ColorMatrixReal {  // one side or both are F32
    Image in, out; Area area; float m[16], add[4];
    ColorMatrixReal(const Matrix& s, const Image& in, const Image& out, const Area& a) : in(in), out(out), area(a) {
        const float scale = in.real == out.real ? 1.f : in.real ? 255.f : 1.f / 255.f;
        for (int i = 0; i < 16; ++i) m[i] = s.m[i] * scale;
        for (int i = 0; i < 4; ++i) add[i] = out.real ? s.add[i] : s.add[i] * 255.f + 0.5f;
    }
    ADR_RS_INLINE void operator()(int y1, int y2) const {
        const int is = in.stored(), os = out.stored(), have = in.vec;
        for (int y = y1; y < y2; ++y) {
            const T* p = in.row<T>(y) + area.x1 * is;
            U* q = out.line<U>(y) + area.x1 * os;
            for (int x = area.x1; x < area.x2; ++x, p += is, q += os) {
                float c[4] = {};
                for (int i = 0; i < have; ++i) c[i] = static_cast<float>(p[i]);
                for (int o = 0; o < os; ++o) {
                    const float v = c[0] * m[o] + c[1] * m[4 + o] + c[2] * m[8 + o] + c[3] * m[12 + o] + add[o];
                    if constexpr (sizeof(U) == 1) q[o] = static_cast<uint8_t>(!(v > 0.f) ? 0.f : v > 255.5f ? 255.5f : v);
                    else q[o] = v;
                }
            }
        }
    }
};
template <int I> void color_matrix8(const Matrix& m, const Image& in, const Image& out, const Area& a) {
    switch (out.vec) {
        case 1: launch(a, 3, ColorMatrix8<I, 1>(m, in, out, a)); break;
        case 2: launch(a, 4, ColorMatrix8<I, 2>(m, in, out, a)); break;
        case 3: launch(a, 6, ColorMatrix8<I, 3>(m, in, out, a)); break;
        default: launch(a, 6, ColorMatrix8<I, 4>(m, in, out, a)); break;
    }
}
inline bool color_matrix(const Matrix& m, const Image& in, const Image& out, const Area& a) {
    if (in.real && out.real) launch(a, 8, ColorMatrixReal<float, float>(m, in, out, a));
    else if (in.real) launch(a, 8, ColorMatrixReal<float, uint8_t>(m, in, out, a));
    else if (out.real) launch(a, 8, ColorMatrixReal<uint8_t, float>(m, in, out, a));
    else switch (in.vec) {
        case 1: color_matrix8<1>(m, in, out, a); break;
        case 2: color_matrix8<2>(m, in, out, a); break;
        case 3: color_matrix8<3>(m, in, out, a); break;
        default: color_matrix8<4>(m, in, out, a); break;
    }
    return true;
}

// ---- Convolution with S * S coefficients (3 or 5), row after row; edges
// repeated. The ARM code takes the four-channel cells between the edges two at
// a time in fixed point (3x3 cuts, 5x5 rounds up a little) and the odd ones as floats.
template <class T, int N, int S> struct Convolve {
    Image in, out; Area area; float c[S * S]; int f[S * S];
    Convolve(const float* s, const Image& in, const Image& out, const Area& a) : in(in), out(out), area(a) {
        for (int i = 0; i < S * S; ++i) { c[i] = s[i]; f[i] = fixed8(s[i], true); }
    }
    ADR_RS_INLINE void single(const T* const* line, T* q, int x) const {
        for (int o = 0; o < N; ++o) {
            float v = 0.f;
            for (int i = 0; i < S; ++i)
                for (int j = 0; j < S; ++j) v += static_cast<float>(line[i][at(x + j - S / 2, in.width) * N + o]) * c[i * S + j];
            if constexpr (sizeof(T) == 1) q[o] = round8(v);
            else q[o] = v;
        }
    }
    ADR_RS_INLINE void operator()(int y1, int y2) const {
        constexpr int H = S / 2;
        for (int y = y1; y < y2; ++y) {
            const T* line[S];
            for (int i = 0; i < S; ++i) line[i] = in.row<T>(at(y + i - H, in.height));
            T* q = out.line<T>(y);
            int x = area.x1;
            if constexpr (sizeof(T) == 1 && N == 4) {
                for (; x < H && x < area.x2; ++x) single(line, q + x * N, x);
                const int pairs = area.x2 - x > 2 * H - 1 ? (area.x2 - x - (2 * H - 1)) >> 1 : 0;
                const int from = x * N, n = pairs * 2 * N;
                for (int k = 0; k < n; ++k) {
                    int v = S == 3 ? 0 : 0x7f + 0x80;
                    for (int i = 0; i < S; ++i)
                        for (int j = 0; j < S; ++j) v += line[i][from + k + (j - H) * N] * f[i * S + j];
                    q[from + k] = clamp8(v >> 8);
                }
                x += pairs * 2;
            }
            for (; x < area.x2; ++x) single(line, q + x * N, x);
        }
    }
};
template <class T, int S> void convolve_type(const float* c, const Image& in, const Image& out, const Area& a) {
    switch (in.stored()) {
        case 1: launch(a, S * S, Convolve<T, 1, S>(c, in, out, a)); break;
        case 2: launch(a, S * S * 2, Convolve<T, 2, S>(c, in, out, a)); break;
        default: launch(a, S * S * 2, Convolve<T, 4, S>(c, in, out, a)); break;
    }
}
template <int S> bool convolve(const float* c, const Image& in, const Image& out, const Area& a) {
    if (in.real != out.real || in.stored() != out.stored()) return false;
    if (in.real) convolve_type<float, S>(c, in, out, a);
    else convolve_type<uint8_t, S>(c, in, out, a);
    return true;
}

// ---- Blend of two pictures of four U8 channels: out = in OP out.
enum BlendMode {
    kClear = 0, kSrc = 1, kDst = 2, kSrcOver = 3, kDstOver = 4, kSrcIn = 5, kDstIn = 6, kSrcOut = 7, kDstOut = 8,
    kSrcAtop = 9, kDstAtop = 10, kXor = 11, kMultiply = 14, kDifference = 21, kAdd = 34, kSubtract = 35,
};
ADR_RS_INLINE uint32_t over255(uint32_t p) { return (p + ((p + 128) >> 8) + 128) >> 8; }  // p / 255, rounded
template <int M> struct Blend {
    Image in, out; Area area;
    ADR_RS_INLINE void operator()(int y1, int y2) const {
        for (int y = y1; y < y2; ++y) {
            const uint8_t* __restrict s = in.row(y) + area.x1 * 4;
            uint8_t* __restrict d = out.line(y) + area.x1 * 4;
            const int n = area.x2 - area.x1;
            for (int x = 0; x < n; ++x) {
                const uint32_t sa = s[x * 4 + 3], da = d[x * 4 + 3];
                for (int i = 0; i < 4; ++i) {
                    const uint32_t a = s[x * 4 + i], b = d[x * 4 + i];
                    uint32_t v = b;
                    if (M == kClear) v = 0;
                    else if (M == kSrc) v = a;
                    else if (M == kSrcOver) v = a + over255(b * (255 - sa));
                    else if (M == kDstOver) v = b + over255(a * (255 - da));
                    else if (M == kSrcIn) v = over255(a * da);
                    else if (M == kDstIn) v = over255(b * sa);
                    else if (M == kSrcOut) v = over255(a * (255 - da));
                    else if (M == kDstOut) v = over255(b * (255 - sa));
                    else if (M == kSrcAtop) v = i == 3 ? b : over255(a * da + b * (255 - sa));
                    else if (M == kDstAtop) v = i == 3 ? a : over255(b * sa + a * (255 - da));
                    else if (M == kXor) v = a ^ b;
                    else if (M == kMultiply) v = over255(a * b);
                    else if (M == kDifference) v = a > b ? a - b : b - a;
                    else if (M == kAdd) v = a + b;
                    else if (M == kSubtract) v = b > a ? b - a : 0;
                    d[x * 4 + i] = static_cast<uint8_t>(v > 255 ? 255 : v);
                }
            }
        }
    }
};
// false: a number that is no blend; the output stays as it was, as on a device.
inline bool blend(int mode, const Image& in, const Image& out, const Area& a) {
    if (in.real || out.real || in.stored() != 4 || out.stored() != 4) return false;
    switch (mode) {
#define ADR_RS_BLEND(name) case name: launch(a, 4, Blend<name>{in, out, a}); return true;
        ADR_RS_BLEND(kClear) ADR_RS_BLEND(kSrc) ADR_RS_BLEND(kSrcOver) ADR_RS_BLEND(kDstOver) ADR_RS_BLEND(kSrcIn)
        ADR_RS_BLEND(kDstIn) ADR_RS_BLEND(kSrcOut) ADR_RS_BLEND(kDstOut) ADR_RS_BLEND(kSrcAtop) ADR_RS_BLEND(kDstAtop)
        ADR_RS_BLEND(kXor) ADR_RS_BLEND(kMultiply) ADR_RS_BLEND(kDifference) ADR_RS_BLEND(kAdd) ADR_RS_BLEND(kSubtract)
#undef ADR_RS_BLEND
        case kDst: return true;
        default: return false;
    }
}

// ---- Look-up tables: one of 256 for each of red, green, blue and alpha.
struct Lut {
    Image in, out; Area area; const uint8_t* table;
    ADR_RS_INLINE void operator()(int y1, int y2) const {
        for (int y = y1; y < y2; ++y) {
            const uint8_t* p = in.row(y);
            uint8_t* q = out.line(y);
            for (int x = area.x1 * 4; x < area.x2 * 4; x += 4) {
                const uint8_t r = table[p[x]], g = table[256 + p[x + 1]], b = table[512 + p[x + 2]], a = table[768 + p[x + 3]];
                q[x] = r; q[x + 1] = g; q[x + 2] = b; q[x + 3] = a;
            }
        }
    }
};
inline bool lut(const uint8_t* table, const Image& in, const Image& out, const Area& a) {
    if (in.real || out.real || in.stored() != 4 || out.stored() != 4) return false;
    launch(a, 4, Lut{in, out, a, table});
    return true;
}
// A cube of colours: red along x, green along y, blue along z; between its
// points the eight neighbours are mixed. Alpha is the input's.
struct Cube { const uint8_t* data = nullptr; size_t stride = 0, slice = 0; int x = 0, y = 0, z = 0; };
struct Lut3d {
    Image in, out; Area area; Cube cube;
    struct Place { int below, above, part; };
    static ADR_RS_INLINE Place place(int value, int count) {
        int t = value * (count - 1);
        t += t >> 8;
        const int below = std::min(t >> 8, count - 1);
        return {below, std::min(below + 1, count - 1), t & 255};
    }
    ADR_RS_INLINE void operator()(int y1, int y2) const {
        for (int y = y1; y < y2; ++y) {
            const uint8_t* p = in.row(y);
            uint8_t* q = out.line(y);
            for (int x = area.x1 * 4; x < area.x2 * 4; x += 4) {
                const Place r = place(p[x], cube.x), g = place(p[x + 1], cube.y), b = place(p[x + 2], cube.z);
                const uint8_t alpha = p[x + 3];
                const auto cell = [this](int cx, int cy, int cz) { return cube.data + cube.slice * static_cast<size_t>(cz) + cube.stride * static_cast<size_t>(cy) + 4 * cx; };
                const uint8_t* corner[8] = {cell(r.below, g.below, b.below), cell(r.below, g.above, b.below), cell(r.below, g.below, b.above), cell(r.below, g.above, b.above),
                                            cell(r.above, g.below, b.below), cell(r.above, g.above, b.below), cell(r.above, g.below, b.above), cell(r.above, g.above, b.above)};
                for (int c = 0; c < 3; ++c) {
                    int side[2];
                    for (int s = 0; s < 2; ++s) {
                        const uint8_t* const* k = corner + s * 4;
                        const int front = (k[0][c] << 8) - k[0][c] * g.part + k[1][c] * g.part, rear = (k[2][c] << 8) - k[2][c] * g.part + k[3][c] * g.part;
                        side[s] = ((front << 8) - front * b.part + rear * b.part + 128) >> 8;
                    }
                    q[x + c] = clamp8((((((side[0] << 8) - side[0] * r.part + side[1] * r.part)) >> 8) + 128) >> 8);
                }
                q[x + 3] = alpha;
            }
        }
    }
};
inline bool lut3d(const Cube& cube, const Image& in, const Image& out, const Area& a) {
    if (in.real || out.real || in.stored() != 4 || out.stored() != 4 || !cube.data || cube.x < 1 || cube.y < 1 || cube.z < 1) return false;
    launch(a, 30, Lut3d{in, out, a, cube});
    return true;
}

// ---- YUV (4:2:0, the range of video) to RGBA.
struct Yuv {
    const uint8_t *y = nullptr, *u = nullptr, *v = nullptr;
    size_t y_stride = 0, uv_stride = 0;
    int step = 1;  // from one U to the next: 2 where U and V lie in one plane
};
ADR_RS_INLINE void yuv_pixel(int y, int u, int v, uint8_t* q) {
    const int luma = 149 * y;
    const auto above = [](int value, int less) { return value > less ? value - less : 0; };
    q[0] = clamp8((above((luma + (v >> 1) + 204 * v) >> 1, (16 * 149 + 64 + 128 * 204) >> 1) + 32) >> 6);
    q[1] = clamp8((above(std::min(luma - 16 * 149 + 128 * 50 + 128 * 104, 65535), 50 * u + 104 * v) + 64) >> 7);
    q[2] = clamp8((above((luma + (u << 2) + 254 * u) >> 1, (16 * 149 + 512 + 128 * 254) >> 1) + 32) >> 6);
    q[3] = 255;
}
struct YuvToRgb {
    Yuv in; Image out; Area area;
    ADR_RS_INLINE void operator()(int y1, int y2) const {
        for (int y = y1; y < y2; ++y) {
            const uint8_t* luma = in.y + in.y_stride * static_cast<size_t>(y);
            const uint8_t* u = in.u + in.uv_stride * static_cast<size_t>(y >> 1);
            const uint8_t* v = in.v + in.uv_stride * static_cast<size_t>(y >> 1);
            uint8_t* q = out.line(y);
            for (int x = area.x1; x < area.x2; ++x) yuv_pixel(luma[x], u[(x >> 1) * in.step], v[(x >> 1) * in.step], q + x * 4);
        }
    }
};
inline bool yuv_to_rgb(const Yuv& in, const Image& out, const Area& a) {
    if (out.real || out.stored() != 4) return false;
    launch(a, 8, YuvToRgb{in, out, a});
    return true;
}

// ---- Resize: bicubic (Catmull-Rom) over four by four cells, edges repeated.
// This is cpu_ref's formula; its ARM code for U8 has 16-bit positions and
// weights in its place, which can differ from it by one step of 255.
ADR_RS_INLINE float cubic(float p0, float p1, float p2, float p3, float x) {
    return p1 + 0.5f * x * (p2 - p0 + x * (2.f * p0 - 5.f * p1 + 4.f * p2 - p3 + x * (3.f * (p1 - p2) + p3 - p0)));
}
template <class T, int N> struct Resize {
    Image in, out; Area area;
    ADR_RS_INLINE void operator()(int y1, int y2) const {
        const float scale_x = static_cast<float>(in.width) / static_cast<float>(out.width), scale_y = static_cast<float>(in.height) / static_cast<float>(out.height);
        const int count = area.x2 - area.x1, n = count * N;
        struct Column { int at[4]; float part; };
        std::vector<Column> columns(static_cast<size_t>(count));
        for (int x = 0; x < count; ++x) {
            const float f = (static_cast<float>(x + area.x1) + 0.5f) * scale_x - 0.5f;
            const int start = static_cast<int>(std::floor(f - 1.f));
            for (int k = 0; k < 4; ++k) columns[static_cast<size_t>(x)].at[k] = adr_rs::at(start + k, in.width) * N;
            columns[static_cast<size_t>(x)].part = f - std::floor(f);
        }
        // Rows of the input already resized along x: the next line of the output wants most of them again.
        std::vector<float> kept(static_cast<size_t>(n) * 4);
        int owner[4] = {-1, -1, -1, -1};
        for (int y = y1; y < y2; ++y) {
            const float f = (static_cast<float>(y) + 0.5f) * scale_y - 0.5f, part = f - std::floor(f);
            const int start = static_cast<int>(std::floor(f - 1.f));
            const float* p[4];
            for (int k = 0; k < 4; ++k) {
                const int from = adr_rs::at(start + k, in.height);
                float* to = kept.data() + static_cast<size_t>(from & 3) * static_cast<size_t>(n);  // four following rows never share a place
                p[k] = to;
                if (owner[from & 3] == from) continue;
                owner[from & 3] = from;
                const T* row = in.row<T>(from);
                for (int x = 0; x < count; ++x) {
                    const Column& c = columns[static_cast<size_t>(x)];
                    for (int o = 0; o < N; ++o)
                        to[x * N + o] = cubic(static_cast<float>(row[c.at[0] + o]), static_cast<float>(row[c.at[1] + o]), static_cast<float>(row[c.at[2] + o]), static_cast<float>(row[c.at[3] + o]), c.part);
                }
            }
            T* q = out.line<T>(y) + area.x1 * N;
            for (int i = 0; i < n; ++i) {
                const float v = cubic(p[0][i], p[1][i], p[2][i], p[3][i], part);
                if constexpr (sizeof(T) == 1) q[i] = round8(v);
                else q[i] = v;
            }
        }
    }
};
template <class T> void resize_type(const Image& in, const Image& out, const Area& a) {
    switch (in.stored()) {
        case 1: launch(a, 8, Resize<T, 1>{in, out, a}); break;
        case 2: launch(a, 16, Resize<T, 2>{in, out, a}); break;
        default: launch(a, 32, Resize<T, 4>{in, out, a}); break;
    }
}
inline bool resize(const Image& in, const Image& out, const Area& a) {
    if (in.real != out.real || in.stored() != out.stored()) return false;
    if (in.real) resize_type<float>(in, out, a);
    else resize_type<uint8_t>(in, out, a);
    return true;
}

// ---- Histogram: 256 counts for each of `vec` channels (three lie as four), or
// 256 counts of one weighted sum of the channels.
struct Histogram {
    Image in; Area area; int channels; const int* dot; std::atomic<uint32_t>* total;
    ADR_RS_INLINE void operator()(int y1, int y2) const {
        const int cell = in.stored(), wide = channels == 3 ? 4 : channels;
        std::vector<uint32_t> count(static_cast<size_t>(256 * wide));
        for (int y = y1; y < y2; ++y) {
            const uint8_t* p = in.row(y) + area.x1 * cell;
            for (int x = area.x1; x < area.x2; ++x, p += cell) {
                if (dot) {
                    int v = 0x7f;
                    for (int i = 0; i < in.vec; ++i) v += dot[i] * p[i];
                    ++count[clamp8(v >> 8)];
                } else {
                    for (int i = 0; i < channels; ++i) ++count[static_cast<size_t>(p[i] * wide + i)];
                }
            }
        }
        for (size_t i = 0; i < count.size(); ++i) total[i].fetch_add(count[i], std::memory_order_relaxed);
    }
};
// `dot` is null for a count of each channel; `result` holds 256 * (1, 2 or 4) numbers.
inline bool histogram(const Image& in, int channels, const float* dot, uint32_t* result, const Area& a) {
    if (in.real || channels < 1 || channels > 4 || (!dot && channels > in.vec) || (dot && channels != 1)) return false;
    int weight[4] = {};
    if (dot) for (int i = 0; i < 4; ++i) weight[i] = static_cast<int>(dot[i] * 256.f + 0.5f);
    std::vector<std::atomic<uint32_t>> total(static_cast<size_t>(256 * (channels == 3 ? 4 : channels)));
    for (auto& t : total) t.store(0, std::memory_order_relaxed);
    launch(a, 4, Histogram{in, a, channels, dot ? weight : nullptr, total.data()});
    for (size_t i = 0; i < total.size(); ++i) result[i] = total[i].load(std::memory_order_relaxed);
    return true;
}
}  // namespace adr_rs
