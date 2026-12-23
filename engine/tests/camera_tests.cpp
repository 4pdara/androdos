// SPDX-License-Identifier: Apache-2.0
// The camera's shared ring, request line and pictures (engine/src/camera_frame.h).
#include "../src/camera_frame.h"
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>

using namespace androdos::camera;

namespace {
int failures = 0;
void expect(bool ok, const char* what) {
    if (!ok) { std::printf("FAILED %s\n", what); ++failures; }
}
bool about(uint32_t pixel, uint32_t rgb, int within) {
    for (int shift : {0, 8, 16})
        if (std::abs(static_cast<int>(pixel >> shift & 255) - static_cast<int>(rgb >> shift & 255)) > within) return false;
    return true;
}
void requests() {
    Open open;
    expect(parse_open("open 1280 720 30", open) && open.width == 1280 && open.height == 720 && open.fps == 30, "open");
    expect(parse_open("open 1920 1080 60", open), "the largest");
    expect(parse_open("open 1080 1920 15", open), "portrait");
    for (const char* bad : {"", "open", "open ", "open 1280 720", "open 1280 720 30 0", "open 1280 720 30 ", "open 1281 720 30", "open 1280 721 30",
                            "open 0 0 30", "open 1922 1080 30", "open 1920 1920 30", "open 1280 720 0", "open 1280 720 61", "open -2 720 30",
                            "open 12800 720 30", "open  1280 720 30", "open 1280,720,30", "OPEN 1280 720 30", "open 4294968576 720 30"})
        expect(!parse_open(bad, open), bad);
    expect(!parse_open("open 1280 720 30" + std::string(100, '0'), open), "long line");
}
void formats() {
    const Open want{1280, 720, 30};
    const double right = format_cost(1280, 720, 30, want);
    expect(right < format_cost(1920, 1080, 30, want) && right < format_cost(640, 480, 30, want), "the asked size first");
    expect(format_cost(1920, 1080, 30, want) < format_cost(640, 480, 30, want), "larger before smaller");
    expect(format_cost(1920, 1080, 30, want) < format_cost(1280, 720, 5, want), "a slow format last");
    expect(format_cost(640, 480, 30, want) < format_cost(0, 0, 30, want) && format_cost(1280, 720, 0, want) > 1e6, "broken formats");
    expect(right < format_cost(1280, 720, 60, want), "the asked rate first");
}
void pictures() {
    constexpr uint32_t w = 640, h = 480;
    std::vector<uint8_t> source(w * h * 4), picture(nv21_bytes(w, h));
    test_picture(source.data(), w, h, 10);
    bgrx_to_nv21(source.data(), w * 4, w, h, picture.data(), w, h);
    // Red, green, blue, white in full range BT.601: Y, V, U.
    const struct { uint32_t x, y; uint8_t luma, v, u; } expected[] = {{100, 60, 76, 255, 85}, {500, 60, 150, 21, 44}, {100, 420, 29, 107, 255}, {500, 420, 255, 128, 128}};
    for (const auto& e : expected) {
        const uint8_t* c = picture.data() + w * h + e.y / 2 * w + e.x / 2 * 2;
        expect(std::abs(picture[e.y * w + e.x] - e.luma) <= 1 && std::abs(c[0] - e.v) <= 1 && std::abs(c[1] - e.u) <= 1, "colours of the test picture");
    }
    const Square square = test_square(w, h, 10);
    expect(square.x == 80 && square.side == 60 && picture[(square.y + 5) * w + square.x + 5] == 0 && picture[(square.y + 5) * w + square.x - 3] != 0, "the square");
    expect(test_square(w, h, 11).x == square.x + 8 && test_square(w, h, 1000000007).x + 60 <= w, "it moves and stays inside");
    // The beat: grey quarters, the same square, in the first fifth of a second.
    std::vector<uint8_t> grey(source.size());
    test_picture(grey.data(), w, h, 10, true);
    expect(grey[0] == 0x80 && grey[1] == 0x80 && grey[2] == 0x80 && grey[(static_cast<size_t>(square.y) * w + square.x) * 4] == 0, "a grey picture with the square");
    expect(test_beat(5000000000) && test_beat(5199999999) && !test_beat(5200000000) && !test_beat(5999999999), "the beat's time");
    // Bottom row first, as some webcams store a picture.
    std::vector<uint8_t> turned(source.size()), again(picture.size());
    for (uint32_t y = 0; y < h; ++y) std::memcpy(&turned[(h - 1 - y) * w * 4], &source[y * w * 4], w * 4);
    bgrx_to_nv21(turned.data() + (h - 1) * w * 4, -static_cast<ptrdiff_t>(w * 4), w, h, again.data(), w, h);
    expect(again == picture, "a negative pitch");
    // Back to pixels, turned and mirrored.
    const uint32_t red = 0xFF0000, green = 0x00FF00, blue = 0x0000FF, white = 0xFFFFFF;
    const struct { int degrees; bool mirror; uint32_t corners[4]; } turns[] = {
        {0, false, {red, green, blue, white}}, {0, true, {green, red, white, blue}}, {90, false, {blue, red, white, green}},
        {180, false, {white, blue, green, red}}, {270, false, {green, white, red, blue}}, {90, true, {white, green, blue, red}}};
    for (const auto& turn : turns) {
        const uint32_t ow = sideways(turn.degrees) ? h : w, oh = sideways(turn.degrees) ? w : h;
        std::vector<uint32_t> pixels(static_cast<size_t>(w) * h);
        nv21_to_pixels(picture.data(), w, h, middle(w, h, w, h), pixels.data(), ow, oh, turn.degrees, turn.mirror, true);
        const uint32_t at[4] = {20 * ow + 20, 20 * ow + ow - 20, (oh - 20) * ow + 20, (oh - 20) * ow + ow - 20};
        bool ok = true;
        for (int i = 0; i < 4; ++i) ok = ok && about(pixels[at[i]], turn.corners[i], 3) && pixels[at[i]] >> 24 == 255;
        expect(ok, ("corners at " + std::to_string(turn.degrees) + (turn.mirror ? " mirrored" : "")).c_str());
    }
    std::vector<uint32_t> android(static_cast<size_t>(w) * h);
    nv21_to_pixels(picture.data(), w, h, middle(w, h, w, h), android.data(), w, h, 0, false, false);
    expect(about(android[20 * w + 20], 0x0000FF, 3), "R, G, B, A in memory");
    // Stretched into a window of another shape, turned.
    std::vector<uint32_t> window(333 * 777 + 1, 7);
    nv21_to_pixels(picture.data(), w, h, middle(w, h, w, h), window.data(), 333, 777, 90, false, true);
    expect(about(window[5 * 333 + 5], blue, 3) && about(window[5 * 333 + 327], red, 3) && about(window[771 * 333 + 5], white, 3) &&
           about(window[771 * 333 + 327], green, 3) && window.back() == 7, "a window of another shape");
    // Another shape: the middle, not a stretched picture.
    for (const auto& size : {std::pair<uint32_t, uint32_t>{320, 240}, {1280, 720}, {176, 144}, {16, 16}, {1080, 1920}, {1920, 1080}}) {
        std::vector<uint8_t> scaled(nv21_bytes(size.first, size.second) + 16, 0xA5);
        nv21_scaled(picture.data(), w, h, scaled.data(), size.first, size.second);
        expect(std::abs(scaled[0] - 76) <= 1 && std::abs(scaled[size.first - 1] - 150) <= 1 && scaled[static_cast<size_t>(size.first) * size.second - 1] >= 254,
               "corners of a scaled picture");
        std::vector<uint8_t> direct(scaled.size(), 0xA5);
        bgrx_to_nv21(source.data(), w * 4, w, h, direct.data(), size.first, size.second);
        expect(std::abs(direct[0] - 76) <= 1 && direct.back() == 0xA5 && scaled.back() == 0xA5, "nothing after the picture");
    }
    const Cut cut = middle(1280, 720, 640, 480);
    expect(cut.width == 960 && cut.height == 720 && cut.x == 160 && cut.y == 0, "the middle of a wide picture");
}
void ring() {
    struct alignas(64) Page { uint8_t bytes[64]; };
    const auto memory = std::make_unique<Page[]>(kRingBytes / 64 + 1);
    void* ring = memory.get();
    auto* header = static_cast<Header*>(ring);
    Picture picture;
    expect(!take(ring, 0, picture), "an empty section");
    header->magic = kMagic;
    header->slots = kSlots;
    expect(!take(ring, 0, picture), "no picture yet");
    std::vector<uint8_t> dark(nv21_bytes(32, 16), 7);
    black(dark.data(), 32, 16);
    std::vector<uint32_t> shown(32 * 16);
    nv21_to_pixels(dark.data(), 32, 16, middle(32, 16, 32, 16), shown.data(), 32, 16, 0, false, true);
    expect(std::all_of(shown.begin(), shown.end(), [](uint32_t p) { return p == 0xff000000u; }), "a blocked camera's picture is black");
    expect(publish(ring, 1921, 1080, 1, [](uint8_t*) {}) == 0 && publish(ring, 1920, 1922, 1, [](uint8_t*) {}) == 0, "a wrong size is not written");
    expect(publish(ring, 64, 32, 5, [](uint8_t* p) { std::memset(p, 7, nv21_bytes(64, 32)); }) == 1, "the first picture");
    expect(take(ring, 0, picture) && picture.number == 1 && picture.time_ns == 5 && picture.width == 64 && picture.nv21.size() == 3072 && picture.nv21[3071] == 7, "taken");
    expect(!take(ring, 1, picture), "not twice");
    // A writer that never waits: every picture taken is whole.
    std::atomic<bool> done{false};
    std::thread writer([&] {
        for (int i = 0; i < 4000; ++i)
            publish(ring, 640, 360, i, [&](uint8_t* p) { std::memset(p, i % 251, nv21_bytes(640, 360)); });
        done = true;
    });
    uint64_t last = 1;
    int taken = 0;
    bool whole = true;
    while (!done || header->newest != last) {
        if (!take(ring, last, picture)) continue;
        for (uint8_t value : picture.nv21) whole = whole && value == picture.nv21[0];
        whole = whole && picture.number > last && picture.nv21[0] == picture.time_ns % 251;
        last = picture.number;
        ++taken;
    }
    writer.join();
    expect(whole && taken > 0 && last == 4001, "whole pictures only");
    header->slot[(last - 1) % kSlots].width = 5000;
    expect(!take(ring, 0, picture), "a wrong size is not read");
}
}  // namespace

int main() {
    requests();
    formats();
    pictures();
    ring();
    std::printf("%s\n", failures ? "camera: FAILED" : "camera: ok");
    return failures ? 1 : 0;
}
