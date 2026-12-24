// The arithmetic of RenderScript's intrinsics (art/framework/windows/
// renderscript_intrinsics.h, art/framework/RENDERSCRIPT-HOST.md) against a
// slow cell by cell copy of the same rules, against the plain floating point
// formulas within their rounding, and against values worked out by hand:
//   clang++ -std=c++20 -O2 -pthread tests/renderscript_intrinsics_test.cpp && ./a.out [--time]
#include "../art/framework/windows/renderscript_intrinsics.h"
#include <chrono>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
using namespace adr_rs;
namespace {
int checks = 0;
void require(bool okay, const std::string& what) { ++checks; if (!okay) throw std::runtime_error(what); }
std::mt19937 random_source(20261224);
// A plane with rows longer than its cells, and a guard after each row.
struct Plane {
    Image image; std::vector<uint8_t> bytes;
    Plane(int w, int h, int vec, bool real = false, int fill = -1) {
        image.width = w; image.height = h; image.vec = vec; image.real = real;
        image.stride = static_cast<size_t>(w) * image.cell() + 16;
        bytes.assign(image.stride * static_cast<size_t>(h), 0xa5);
        for (int y = 0; y < h; ++y)
            for (int i = 0; i < w * image.stored(); ++i) {
                const uint8_t v = static_cast<uint8_t>(fill < 0 ? random_source() : static_cast<unsigned>(fill));
                if (real) reinterpret_cast<float*>(&bytes[image.stride * static_cast<size_t>(y)])[i] = static_cast<float>(v) / 255.f;
                else bytes[image.stride * static_cast<size_t>(y) + static_cast<size_t>(i)] = v;
            }
        image.data = bytes.data();
    }
    int get(int x, int y, int c) const { return image.row(y)[x * image.stored() + c]; }
    float getf(int x, int y, int c) const { return image.row<float>(y)[x * image.stored() + c]; }
};
// `out` is `expected` inside the area and as `before` everywhere else, guards too.
void same(const Plane& out, const std::vector<uint8_t>& before, const Area& a, const std::string& what, const std::function<int(int, int, int)>& expected) {
    std::vector<uint8_t> want = before;
    const int n = out.image.stored();
    for (int y = a.y1; y < a.y2; ++y)
        for (int x = a.x1; x < a.x2; ++x)
            for (int c = 0; c < n; ++c) want[out.image.stride * static_cast<size_t>(y) + static_cast<size_t>(x * n + c)] = static_cast<uint8_t>(expected(x, y, c));
    require(want == out.bytes, what);
}
struct Shape { int w, h; };
const Shape shapes[] = {{1, 1}, {1, 9}, {9, 1}, {2, 2}, {3, 5}, {5, 3}, {17, 13}, {64, 40}, {131, 77}};
std::vector<Area> areas(int w, int h) {
    std::vector<Area> all{{0, w, 0, h}};
    if (w > 2 && h > 2) { all.push_back({1, w - 1, 1, h - 1}); all.push_back({w / 2, w, h / 2, h}); all.push_back({w / 3, w / 3 + 1, 0, h}); }
    return all;
}
std::string name(const char* what, const Shape& s, const Area& a, int n) {
    return std::string(what) + " " + std::to_string(s.w) + "x" + std::to_string(s.h) + " area " + std::to_string(a.x1) + "," + std::to_string(a.y1) + "-" + std::to_string(a.x2) + "," + std::to_string(a.y2) + " " + std::to_string(n);
}

void blur_checks() {
    for (float radius : {0.1f, 1.f, 1.5f, 5.f, 12.3f, 25.f})
        for (int vec : {1, 4})
            for (const Shape& s : shapes)
                for (const Area& a : areas(s.w, s.h)) {
                    const Plane in(s.w, s.h, vec); Plane out(s.w, s.h, vec);
                    const auto before = out.bytes;
                    // The weights, in double precision.
                    const int r = static_cast<int>(std::ceil(radius));
                    const double sigma = 0.4 * radius + 0.6;
                    std::vector<double> weight; double total = 0;
                    for (int i = -r; i <= r; ++i) { weight.push_back(std::exp(-i * i / (2 * sigma * sigma))); total += weight.back(); }
                    require(blur(radius, in.image, out.image, a), "blur runs");
                    const BlurWeights w(radius);
                    require(w.radius == r, "blur radius");
                    for (int i = 0; i <= r; ++i) require(std::abs(w.fixed[i] - weight[static_cast<size_t>(r + i)] / total * 65536) < 1.01, "blur weight");
                    double worst = 0;
                    same(out, before, a, name("blur", s, a, vec), [&](int x, int y, int c) {
                        uint64_t across = 0; double exact = 0;
                        for (int i = -r; i <= r; ++i) {
                            uint64_t down = 0; double real = 0;
                            for (int j = -r; j <= r; ++j) {
                                const int v = in.get(at(x + i, s.w), at(y + j, s.h), c);
                                down += static_cast<uint64_t>(v) * w.fixed[std::abs(j)]; real += v * weight[static_cast<size_t>(r + j)] / total;
                            }
                            across += ((down + 256) >> 9) * w.fixed[std::abs(i)]; exact += real * weight[static_cast<size_t>(r + i)] / total;
                        }
                        const int v = std::min<int>(255, static_cast<int>((((across + 32768) >> 16) + 64) >> 7));
                        worst = std::max(worst, std::abs(v - exact));
                        return v;
                    });
                    require(worst < 0.7, "blur is the Gaussian");
                }
    for (int value : {0, 1, 77, 128, 254, 255})
        for (float radius : {0.5f, 1.f, 3.f, 5.f, 10.f, 24.f, 25.f}) {
            const Plane in(40, 30, 4, false, value); Plane out(40, 30, 4);
            const auto before = out.bytes;
            blur(radius, in.image, out.image, {0, 40, 0, 30});
            same(out, before, {0, 40, 0, 30}, "an even colour stays", [value](int, int, int) { return value; });
        }
    // One white cell in black, radius 1: the weights are .3642 beside .6357... of the middle.
    Plane in(5, 5, 1, false, 0); Plane out(5, 5, 1);
    in.image.line(2)[2] = 255;
    blur(1.f, in.image, out.image, {0, 5, 0, 5});
    const double side = std::exp(-0.5), sum = 1 + 2 * side;
    require(std::abs(out.get(2, 2, 0) - 255 / sum / sum) < 0.7 && std::abs(out.get(1, 2, 0) - 255 * side / sum / sum) < 0.7 && std::abs(out.get(3, 3, 0) - 255 * side * side / sum / sum) < 0.7 && out.get(0, 2, 0) == 0, "blur of one cell");
}

void matrix_checks() {
    Matrix grey;  // ScriptIntrinsicColorMatrix.setGreyscale
    const float luma[3] = {0.299f, 0.587f, 0.114f};
    for (int i = 0; i < 3; ++i) for (int o = 0; o < 3; ++o) grey.m[i * 4 + o] = luma[i];
    Plane one(3, 1, 4, false, 255), made(3, 1, 4);
    const uint8_t colours[12] = {255, 0, 0, 255, 255, 255, 255, 255, 10, 200, 30, 128};
    std::memcpy(one.image.data, colours, 12);
    color_matrix(grey, one.image, made.image, {0, 3, 0, 1});
    const uint8_t greys[12] = {76, 76, 76, 255, 255, 255, 255, 255, 123, 123, 123, 128};  // 77, 150 and 29 of 256
    require(!std::memcmp(made.image.data, greys, 12), "greyscale");
    std::uniform_real_distribution<float> any(-1.5f, 1.5f);
    for (int turn = 0; turn < 20; ++turn) {
        Matrix m;
        for (float& v : m.m) v = any(random_source);
        for (float& v : m.add) v = any(random_source) * 0.3f;
        for (const Shape& s : {Shape{1, 1}, Shape{7, 3}, Shape{37, 11}})
            for (const Area& a : areas(s.w, s.h))
                for (int i = 1; i <= 4; ++i)
                    for (int o = 1; o <= 4; ++o) {
                        const Plane in(s.w, s.h, i); Plane out(s.w, s.h, o);
                        const auto before = out.bytes;
                        color_matrix(m, in.image, out.image, a);
                        same(out, before, a, name("matrix", s, a, i * 10 + o), [&](int x, int y, int c) {
                            if (c >= o) return 0;
                            int v = static_cast<int>(m.add[c] * 65536.f + 0.5f); double real = m.add[c] * 257.0;
                            for (int k = 0; k < i; ++k) { v += in.get(x, y, k) * static_cast<int>(m.m[k * 4 + c] * 256.f + 0.5f); real += in.get(x, y, k) * static_cast<double>(m.m[k * 4 + c]); }
                            v = std::clamp(v >> 8, 0, 255);
                            require(std::abs(v - std::clamp(real, 0.0, 255.0)) < 5, "matrix is the matrix");  // 4 coefficients of 1/256
                            return v;
                        });
                    }
        const Plane bytes(37, 11, 4), reals(37, 11, 4, true); Plane real(37, 11, 4, true), byte(37, 11, 4);
        const Area all{0, 37, 0, 11};
        color_matrix(m, bytes.image, real.image, all);
        for (int c = 0; c < 4; ++c) {
            double v = m.add[c];
            for (int k = 0; k < 4; ++k) v += bytes.get(5, 6, k) / 255.0 * m.m[k * 4 + c];
            require(std::abs(real.getf(5, 6, c) - v) < 1e-4, "matrix U8 to F32");
        }
        color_matrix(m, reals.image, real.image, all); color_matrix(m, reals.image, byte.image, all);
        for (int c = 0; c < 4; ++c) {
            double v = m.add[c];
            for (int k = 0; k < 4; ++k) v += static_cast<double>(reals.getf(36, 10, k)) * m.m[k * 4 + c];
            require(std::abs(real.getf(36, 10, c) - v) < 1e-4, "matrix F32 to F32");
            require(std::abs(byte.get(36, 10, c) - std::clamp(v * 255, 0.0, 255.0)) < 0.51, "matrix F32 to U8");
        }
    }
}

template <int S> void convolve_checks() {
    std::uniform_real_distribution<float> any(-0.4f, 0.6f);
    for (const Shape& s : shapes)
        for (const Area& a : areas(s.w, s.h))
            for (int vec : {1, 2, 3, 4}) {
                float c[S * S];
                for (float& v : c) v = any(random_source);
                const Plane in(s.w, s.h, vec); Plane out(s.w, s.h, vec);
                require(convolve<S>(c, in.image, out.image, a), "convolve runs");
                for (int y = 0; y < s.h; ++y)
                    for (int x = 0; x < s.w; ++x)
                        for (int k = 0; k < out.image.stored(); ++k) {
                            if (x < a.x1 || x >= a.x2 || y < a.y1 || y >= a.y2) continue;
                            double v = 0;
                            for (int i = 0; i < S; ++i) for (int j = 0; j < S; ++j) v += in.get(at(x + j - S / 2, s.w), at(y + i - S / 2, s.h), k) * static_cast<double>(c[i * S + j]);
                            require(std::abs(out.get(x, y, k) - std::clamp(v, 0.0, 255.0)) <= 1 + S * S * 0.5, name("convolve", s, a, vec));
                        }
                float only[S * S] = {}; only[S * S / 2] = 1;
                Plane copy(s.w, s.h, vec);
                const auto before = copy.bytes;
                convolve<S>(only, in.image, copy.image, a);
                same(copy, before, a, name("convolve with one", s, a, vec), [&](int x, int y, int k) { return in.get(x, y, k); });
                const Plane reals(s.w, s.h, vec, true); Plane made(s.w, s.h, vec, true);
                convolve<S>(only, reals.image, made.image, {0, s.w, 0, s.h});
                require(made.bytes == reals.bytes, "convolve of F32");
            }
}

void blend_checks() {
    const int modes[] = {kClear, kSrc, kDst, kSrcOver, kDstOver, kSrcIn, kDstIn, kSrcOut, kDstOut, kSrcAtop, kDstAtop, kXor, kMultiply, kDifference, kAdd, kSubtract};
    const auto part = [](int p) { return (p + ((p + 128) >> 8) + 128) >> 8; };
    for (int p = 0; p <= 255 * 255; ++p) require(part(p) == (p * 2 + 255) / 510, "division by 255");
    for (int mode : modes)
        for (const Shape& s : {Shape{1, 1}, Shape{33, 9}})
            for (const Area& a : areas(s.w, s.h)) {
                const Plane in(s.w, s.h, 4); Plane out(s.w, s.h, 4);
                const auto before = out.bytes;
                require(blend(mode, in.image, out.image, a), "blend runs");
                same(out, before, a, name("blend", s, a, mode), [&](int x, int y, int c) {
                    const uint8_t* old = &before[out.image.stride * static_cast<size_t>(y) + static_cast<size_t>(x) * 4];
                    const int i = in.get(x, y, c), ia = in.get(x, y, 3), o = old[c], oa = old[3];
                    int v = 0;
                    switch (mode) {
                        case kClear: v = 0; break;
                        case kSrc: v = i; break;
                        case kDst: v = o; break;
                        case kSrcOver: v = i + part(o * (255 - ia)); break;
                        case kDstOver: v = o + part(i * (255 - oa)); break;
                        case kSrcIn: v = part(i * oa); break;
                        case kDstIn: v = part(o * ia); break;
                        case kSrcOut: v = part(i * (255 - oa)); break;
                        case kDstOut: v = part(o * (255 - ia)); break;
                        case kSrcAtop: v = c == 3 ? oa : part(i * oa + o * (255 - ia)); break;
                        case kDstAtop: v = c == 3 ? ia : part(o * ia + i * (255 - oa)); break;
                        case kXor: v = i ^ o; break;
                        case kMultiply: v = part(i * o); break;
                        case kDifference: v = std::abs(i - o); break;
                        case kAdd: v = i + o; break;
                        case kSubtract: v = o - i; break;
                    }
                    return std::clamp(v, 0, 255);
                });
            }
    Plane in(2, 2, 4), out(2, 2, 4);
    const auto before = out.bytes;
    require(!blend(13, in.image, out.image, {0, 2, 0, 2}) && before == out.bytes, "a number that is no blend");
}

void lut_checks() {
    std::vector<uint8_t> table(1024);
    for (uint8_t& v : table) v = static_cast<uint8_t>(random_source());
    const Plane in(19, 7, 4); Plane out(19, 7, 4);
    const Area a{2, 18, 1, 7};
    auto before = out.bytes;
    lut(table.data(), in.image, out.image, a);
    same(out, before, a, "lut", [&](int x, int y, int c) { return table[static_cast<size_t>(c * 256 + in.get(x, y, c))]; });
    // A cube whose points are their own colours changes a colour by its rounding only.
    for (int n : {2, 5, 16, 33}) {
        const size_t stride = static_cast<size_t>(n) * 4 + 12;
        std::vector<uint8_t> cube(stride * static_cast<size_t>(n * n));
        for (int z = 0; z < n; ++z) for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
            uint8_t* p = &cube[stride * static_cast<size_t>(z * n + y) + static_cast<size_t>(x) * 4];
            p[0] = static_cast<uint8_t>(std::lround(255.0 * x / (n - 1))); p[1] = static_cast<uint8_t>(std::lround(255.0 * y / (n - 1))); p[2] = static_cast<uint8_t>(std::lround(255.0 * z / (n - 1))); p[3] = 9;
        }
        lut3d({cube.data(), stride, stride * static_cast<size_t>(n), n, n, n}, in.image, out.image, {0, 19, 0, 7});
        for (int y = 0; y < 7; ++y) for (int x = 0; x < 19; ++x) {
            for (int c = 0; c < 3; ++c) require(std::abs(out.get(x, y, c) - in.get(x, y, c)) <= 2, "3D lut of size " + std::to_string(n));
            require(out.get(x, y, 3) == in.get(x, y, 3), "3D lut keeps alpha");
        }
    }
}

void yuv_checks() {
    for (int y = 0; y < 256; ++y)
        for (int u = 0; u < 256; u += 3)
            for (int v = 0; v < 256; v += 3) {
                uint8_t p[4];
                yuv_pixel(y, u, v, p);
                const double l = 1.164 * (y - 16), want[3] = {l + 1.596 * (v - 128), l - 0.391 * (u - 128) - 0.813 * (v - 128), l + 2.018 * (u - 128)};
                for (int c = 0; c < 3; ++c) require(std::abs(p[c] - std::clamp(want[c], 0.0, 255.0)) < 1.6, "yuv colour");
                require(p[3] == 255, "yuv alpha");
            }
    uint8_t p[4];
    yuv_pixel(16, 128, 128, p); require(!p[0] && !p[1] && !p[2], "yuv black");
    yuv_pixel(235, 128, 128, p); require(p[0] == 255 && p[1] == 255 && p[2] == 255, "yuv white");
    // NV21 of an odd width: V before U, both for two columns and two rows.
    const Plane luma(7, 5, 1), chroma(8, 3, 1); Plane out(7, 5, 4);
    const auto before = out.bytes;
    const Area a{1, 7, 0, 5};
    yuv_to_rgb({luma.image.data, chroma.image.data + 1, chroma.image.data, luma.image.stride, chroma.image.stride, 2}, out.image, a);
    same(out, before, a, "NV21", [&](int x, int y, int c) { uint8_t q[4]; yuv_pixel(luma.get(x, y, 0), chroma.get(x / 2 * 2 + 1, y / 2, 0), chroma.get(x / 2 * 2, y / 2, 0), q); return static_cast<int>(q[c]); });
}

void resize_checks() {
    const auto reference = [](const Plane& in, const Plane& out, int x, int y, int c) {
        const float sx = static_cast<float>(in.image.width) / out.image.width, sy = static_cast<float>(in.image.height) / out.image.height;
        const float fx = (x + 0.5f) * sx - 0.5f, fy = (y + 0.5f) * sy - 0.5f;
        float p[4];
        for (int j = 0; j < 4; ++j) {
            float q[4];
            for (int i = 0; i < 4; ++i) q[i] = static_cast<float>(in.get(at(static_cast<int>(std::floor(fx - 1)) + i, in.image.width), at(static_cast<int>(std::floor(fy - 1)) + j, in.image.height), c));
            p[j] = cubic(q[0], q[1], q[2], q[3], fx - std::floor(fx));
        }
        return static_cast<int>(round8(cubic(p[0], p[1], p[2], p[3], fy - std::floor(fy))));
    };
    for (const Shape& from : shapes)
        for (const Shape& to : shapes)
            for (int vec : {1, 2, 4})
                for (const Area& a : areas(to.w, to.h)) {
                    const Plane in(from.w, from.h, vec); Plane out(to.w, to.h, vec);
                    const auto before = out.bytes;
                    require(resize(in.image, out.image, a), "resize runs");
                    same(out, before, a, name("resize", to, a, vec), [&](int x, int y, int c) { return reference(in, out, x, y, c); });
                }
    const Plane in(31, 17, 4); Plane out(31, 17, 4);
    resize(in.image, out.image, {0, 31, 0, 17});
    require(in.bytes == out.bytes, "resize to the same size");
    const Plane real(31, 17, 2, true); Plane made(31, 17, 2, true);
    resize(real.image, made.image, {0, 31, 0, 17});
    require(real.bytes == made.bytes, "resize of F32");
}

void histogram_checks() {
    const Area a{3, 200, 1, 90};
    for (int have = 1; have <= 4; ++have) {
        const Plane in(211, 97, have);
        for (int want = 1; want <= have; ++want) {
            const int wide = want == 3 ? 4 : want;
            std::vector<uint32_t> got(static_cast<size_t>(256 * wide), 7), count(static_cast<size_t>(256 * wide));
            require(histogram(in.image, want, nullptr, got.data(), a), "histogram runs");
            for (int y = a.y1; y < a.y2; ++y) for (int x = a.x1; x < a.x2; ++x) for (int c = 0; c < want; ++c) ++count[static_cast<size_t>(in.get(x, y, c) * wide + c)];
            require(got == count, "histogram");
        }
        const float dot[4] = {0.299f, 0.587f, 0.114f, 0};
        std::vector<uint32_t> got(256), count(256);
        histogram(in.image, 1, dot, got.data(), a);
        const int w[4] = {77, 150, 29, 0};
        for (int y = a.y1; y < a.y2; ++y) for (int x = a.x1; x < a.x2; ++x) { int v = 0x7f; for (int c = 0; c < have; ++c) v += in.get(x, y, c) * w[c]; ++count[static_cast<size_t>(v >> 8)]; }
        require(got == count, "histogram of the brightness");
    }
    require(!histogram(Plane(4, 4, 1).image, 4, nullptr, nullptr, {0, 4, 0, 4}), "histogram of channels that are not there");
}

// Threads and instruction sets give the same picture.
void sameness_checks() {
    const Plane in(1931, 1083, 4); Plane whole(1931, 1083, 4, false, 0), plain(1931, 1083, 4, false, 0);
    const Area all{0, 1931, 0, 1083};
    blur(25.f, in.image, whole.image, all);
    rows_plain(Blur<4>{BlurWeights(25.f), in.image, plain.image, all}, 0, 1083);
    require(whole.bytes == plain.bytes, "blur in threads");
    Matrix m; m.m[4] = 0.3f; m.add[2] = 0.1f;
    color_matrix(m, in.image, whole.image, all);
    rows_plain(ColorMatrix8<4, 4>(m, in.image, plain.image, all), 0, 1083);
    require(whole.bytes == plain.bytes, "matrix in threads");
    Plane half(965, 541, 4, false, 0), half_plain(965, 541, 4, false, 0);
    resize(in.image, half.image, {0, 965, 0, 541});
    rows_plain(Resize<uint8_t, 4>{in.image, half_plain.image, {0, 965, 0, 541}}, 0, 541);
    require(half.bytes == half_plain.bytes, "resize in threads");
}

template <class F> void timed(const char* what, const F& run) {
    run();
    double best = 1e9;
    for (int i = 0; i < 5; ++i) {
        const auto start = std::chrono::steady_clock::now();
        run();
        best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }
    std::cout << what << ": " << best << " ms\n";
}
void times() {
    const Plane in(1920, 1080, 4); Plane out(1920, 1080, 4), half(960, 540, 4);
    const Area all{0, 1920, 0, 1080};
    std::cout << "1920x1080 RGBA, processors " << std::thread::hardware_concurrency() << ", AVX2 " << has_avx2() << "\n";
    timed("blur 25", [&] { blur(25.f, in.image, out.image, all); });
    timed("blur 25, one thread", [&] { rows(Blur<4>{BlurWeights(25.f), in.image, out.image, all}, 0, 1080); });
    timed("blur 25, one thread, no AVX2", [&] { rows_plain(Blur<4>{BlurWeights(25.f), in.image, out.image, all}, 0, 1080); });
    timed("blur 25, 480x270", [&] { blur(25.f, in.image, out.image, {0, 480, 0, 270}); });
    timed("colour matrix, one thread", [&] { rows(ColorMatrix8<4, 4>(Matrix{}, in.image, out.image, all), 0, 1080); });
    float c[25]; for (float& v : c) v = 0.04f;
    timed("convolve 3x3, one thread", [&] { rows(Convolve<uint8_t, 4, 3>(c, in.image, out.image, all), 0, 1080); });
    timed("convolve 5x5, one thread", [&] { rows(Convolve<uint8_t, 4, 5>(c, in.image, out.image, all), 0, 1080); });
    timed("blend SRC_OVER, one thread", [&] { rows(Blend<kSrcOver>{in.image, out.image, all}, 0, 1080); });
    timed("resize to a half, one thread", [&] { rows(Resize<uint8_t, 4>{in.image, half.image, {0, 960, 0, 540}}, 0, 540); });
}
}  // namespace
int main(int count, char** arguments) try {
    if (count > 1 && std::string(arguments[1]) == "--time") { times(); return 0; }
    blur_checks(); matrix_checks(); convolve_checks<3>(); convolve_checks<5>(); blend_checks(); lut_checks(); yuv_checks(); resize_checks(); histogram_checks(); sameness_checks();
    std::cout << "RenderScript intrinsics: " << checks << " checks\n";
} catch (const std::exception& error) { std::cerr << "FAILED: " << error.what() << "\n"; return 1; }
