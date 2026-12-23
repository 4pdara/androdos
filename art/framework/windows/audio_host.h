// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows) host audio server: the in-process role of AudioFlinger
// for the app (art/framework/MEDIA-HOST.md). A TrackShared is what a device
// keeps in the track's shared control block (audio_track_cblk_t) and in
// AudioFlinger's Track: the client (host AudioTrack, audio_track.cpp) writes
// frames, the mixer thread (audio_flinger.cpp) consumes them at the output's
// pace, mixes and renders them to Windows (WASAPI shared mode) or, without an
// audio endpoint, to a capture sink that keeps the same clock. Both sides
// record what passed: the frames the server consumed from each track and the
// frames the renderer received, with SHA-256 digests (proof lines on stderr).
#pragma once
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <system/audio.h>

namespace androdos::audio {

// FIPS 180-4 SHA-256, incremental.
class Sha256 {
public:
    Sha256() { reset(); }
    void reset();
    void update(const void* data, size_t length);
    std::string hex();  // finishes; the object is reset afterwards
private:
    void block(const uint8_t* p);
    uint32_t h[8];
    uint8_t buffer[64];
    uint64_t bytes = 0;
    size_t used = 0;
};

constexpr uint32_t kOutputRate = 48000;     // the host output (mixer) rate
constexpr uint32_t kOutputChannels = 2;     // stereo, 16-bit PCM to the renderer
constexpr size_t kOutputPeriodFrames = 480; // 10 ms mixer period
constexpr uint32_t kOutputLatencyMs = 40;   // what AudioSystem reports (output buffer depth)

struct TrackShared {
    enum ServerState { IDLE, FILLING, ACTIVE, PAUSED, STOPPING, STOPPED };
    // Fixed at creation.
    int id = 0;
    audio_stream_type_t stream = AUDIO_STREAM_MUSIC;
    audio_format_t format = AUDIO_FORMAT_PCM_16_BIT;
    uint32_t channels = 2;
    size_t frameSize = 4;
    size_t frameCount = 0;           // capacity (ring frames, or static buffer frames)
    bool isStatic = false;
    uint8_t* data = nullptr;         // the ring, or the app's static buffer
    std::vector<uint8_t> ring;

    std::mutex lock;
    std::condition_variable space;   // writers wait for room
    // Under lock.
    ServerState state = IDLE;
    uint32_t sampleRate = 48000;     // the playback rate (AudioTrack.setPlaybackRate)
    float volume[2] = {1.0f, 1.0f};
    size_t bufferSize = 0;           // usable frames (setBufferSizeInFrames)
    size_t startThreshold = 0;       // frames needed before a (re)started track plays
    uint64_t written = 0;            // frames the client wrote (stream)
    uint64_t consumed = 0;           // frames the server took (stream and static): the position
    uint64_t interrupts = 0;         // pause/stop/flush/release wake blocked writers
    bool released = false;
    // Static buffers: the play position and the loop, as the static proxy keeps them.
    size_t staticPosition = 0;
    uint32_t loopStart = 0, loopEnd = 0;
    int loopCount = 0;
    bool bufferEnd = false;
    uint32_t underruns = 0;
    bool inUnderrun = false;
    // The latest server position and when it was taken (CLOCK_MONOTONIC ns).
    uint64_t timestampPosition = 0;
    int64_t timestampNanos = 0;
    // Proof: every byte the server consumed from this track, in order.
    Sha256 consumedHash;
    // Mixer-only resampler state (source frames as float stereo, phase 32.32).
    std::vector<float> fifo;
    uint64_t phase = 0;
};

std::shared_ptr<TrackShared> createTrack(audio_stream_type_t stream, audio_format_t format, uint32_t channels,
                                         uint32_t sampleRate, size_t frameCount, void* staticData);
// Removes the track from the mixer and prints its proof line.
void releaseTrack(const std::shared_ptr<TrackShared>& track);
// After a client state change (start, data, pause, stop, flush).
void wakeMixer();
bool streamActive(audio_stream_type_t stream);
int64_t monotonicNanos();
size_t bytesPerSample(audio_format_t format);
// Starts the output (its thread, and the Windows endpoint it opens) ahead of
// the first track, which starts it otherwise: opening takes 8-45 ms on the
// test hosts, and a track's first sound waits for it.
void openOutput();

}  // namespace androdos::audio
