// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The AudioSink NuPlayer plays its sound into (art/framework/MEDIA-HOST.md,
// milestone 3): MediaPlayerService::AudioOutput's role, over the host
// AudioTrack (art/framework/windows/audio_track.cpp, libaudioclient's
// AudioTrack API) and so into the host audio server of milestone 1. As
// AudioOutput for a non-offloaded player without a callback (NuPlayer's
// renderer writes PCM from its own thread): a streaming track opened with
// the stream's rate and channel mask, positions and timestamps from the
// track (NuPlayer's MediaClock anchors A/V sync on them), blocking writes.
// Offload, direct outputs, volume shapers and playback rates other than 1
// are refused, as the host AudioTrack refuses them.
//
// Each run of sound between flushes (a seek flushes; the renderer may close
// and reopen the track within a run when the decoder's format settles) is
// reported as one ANDRODOS_PLAYER_AUDIO line when it ends or the sink is
// destroyed: its frames and the SHA-256 of the PCM NuPlayer wrote (the
// Windows test compares the first run with the decoders' reference decode
// of the stream).
#include <media/AudioTrack.h>
#include <media/MediaPlayerInterface.h>
#include <utils/Log.h>
#include <utils/Mutex.h>
#include <utils/Timers.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include "../player/host_audio_sink.h"
#include "../sha256.h"

namespace androdos::audio { void openOutput(); }   // audio_host.h (audio_flinger.cpp)

namespace android {

namespace {
class HostAudioOutput : public HostAudioSink {
public:
    explicit HostAudioOutput(audio_session_t session) : mSession(session) {}
    ~HostAudioOutput() override {
        close();
        endSegment();
    }

    bool ready() const override { return mTrack != nullptr; }
    ssize_t bufferSize() const override { return mTrack != nullptr ? mTrack->frameCount() * frameSize() : NO_INIT; }
    ssize_t frameCount() const override { return mTrack != nullptr ? static_cast<ssize_t>(mTrack->frameCount()) : NO_INIT; }
    ssize_t channelCount() const override { return mTrack != nullptr ? static_cast<ssize_t>(mTrack->channelCount()) : NO_INIT; }
    ssize_t frameSize() const override { return mTrack != nullptr ? static_cast<ssize_t>(mTrack->channelCount()) * 2 : NO_INIT; }
    uint32_t latency() const override { return mTrack != nullptr ? mTrack->latency() : 0; }
    float msecsPerFrame() const override { return mSampleRate ? 1000.0f / mSampleRate : 0; }
    status_t getPosition(uint32_t* position) const override {
        return mTrack != nullptr ? mTrack->getPosition(position) : NO_INIT;
    }
    status_t getTimestamp(AudioTimestamp& ts) const override {
        const status_t result = mTrack != nullptr ? mTrack->getTimestamp(ts) : NO_INIT;
        // The first timestamp with a played position (NuPlayer starts its
        // clock updates on it), once per run of sound.
        if (result == OK && ts.mPosition > 0 && !mTimestampSeen) {
            mTimestampSeen = true;
            // When the server took the first frame: the timestamp's time less its position.
            event("timestamp", ts.mPosition, ts.mTime.tv_sec * 1000000LL + ts.mTime.tv_nsec / 1000 -
                                                  (mSampleRate ? static_cast<int64_t>(ts.mPosition) * 1000000LL / mSampleRate : 0));
        }
        return result;
    }
    // MediaPlayerService::AudioOutput::getPlayedOutDurationUs: the sound the
    // track has played at nowUs. From its timestamp; WOULD_BLOCK (a track
    // started from stopped or flushed, before its first presented frame)
    // means none; otherwise (no timestamp issued yet, or a stopping track)
    // its position, taken as played half the track's latency from now.
    // NuPlayer asks for it when it anchors its clock on the sound (at the
    // start of a decoded buffer, at most every 20 ms): once more than the
    // stream's encoder delay has played (AAC: 1024 frames, 21 ms at 48 kHz;
    // 2048 of some encoders), the anchor is accepted, and the run of sound
    // has started (startAllowance).
    int64_t getPlayedOutDurationUs(int64_t nowUs) const override {
        const int64_t playedUs = playedOutDurationUs(nowUs);
        if (!mStarted && playedUs >= kStartedUs) {
            mStarted = true;
            event("anchored", static_cast<uint32_t>(playedUs * mSampleRate / 1000000));
        }
        return playedUs;
    }

private:
    int64_t playedOutDurationUs(int64_t nowUs) const {
        if (mTrack == nullptr || !mSampleRate) return 0;
        uint32_t numFramesPlayed = 0;
        int64_t numFramesPlayedAtUs = nowUs;
        AudioTimestamp ts;
        const status_t res = mTrack->getTimestamp(ts);
        if (res == OK) {
            numFramesPlayed = ts.mPosition;
            numFramesPlayedAtUs = ts.mTime.tv_sec * 1000000LL + ts.mTime.tv_nsec / 1000;
        } else if (res != WOULD_BLOCK) {
            if (mTrack->getPosition(&numFramesPlayed) != OK) numFramesPlayed = 0;
            numFramesPlayedAtUs = nowUs + 1000LL * mTrack->latency() / 2;
        }
        int64_t durationUs = static_cast<int64_t>(static_cast<int32_t>(numFramesPlayed)) * 1000000LL / mSampleRate + nowUs - numFramesPlayedAtUs;
        if (durationUs < 0) durationUs = 0;
        return durationUs;
    }

public:
    status_t getFramesWritten(uint32_t* written) const override {
        if (mTrack == nullptr) return NO_INIT;
        *written = static_cast<uint32_t>(mFramesWritten);
        return OK;
    }
    audio_session_t getSessionId() const override { return mSession; }
    // What the app's attributes stand for: NuPlayerDriver does not repeat a
    // sound that loops by its own tag (ANDROID_LOOP) as a notification.
    audio_stream_type_t getAudioStreamType() const override { return mStreamType; }
    void setAudioStreamType(audio_stream_type_t type) override { mStreamType = type; }
    void setVolume(float left, float right) override {
        Mutex::Autolock lock(mTrackLock);
        mLeft = left;
        mRight = right;
        if (mTrack != nullptr) mTrack->setVolume(left, right);
    }
    uint32_t getSampleRate() const override { return mSampleRate; }
    int64_t getBufferDurationInUs() const override {
        return mTrack != nullptr && mSampleRate ? static_cast<int64_t>(mTrack->frameCount()) * 1000000LL / mSampleRate : 0;
    }
    audio_output_flags_t getFlags() const override { return AUDIO_OUTPUT_FLAG_NONE; }

    status_t open(uint32_t sampleRate, int channelCount, audio_channel_mask_t channelMask, audio_format_t format, int bufferCount,
                  AudioCallback cb, const wp<RefBase>&, audio_output_flags_t flags, const audio_offload_info_t* offloadInfo, bool,
                  uint32_t suggestedFrameCount) override {
        close();
        // NuPlayer writes PCM itself (no callback); offload is not available.
        if (cb || offloadInfo || (flags & AUDIO_OUTPUT_FLAG_COMPRESS_OFFLOAD) || format != AUDIO_FORMAT_PCM_16_BIT) {
            return BAD_VALUE;
        }
        if (channelMask == CHANNEL_MASK_USE_CHANNEL_ORDER) channelMask = audio_channel_out_mask_from_count(channelCount);
        // AudioOutput's frame count: bufferCount periods of the output, or the suggestion.
        size_t frameCount = suggestedFrameCount;
        if (!frameCount) {
            size_t minimum = 0;
            if (AudioTrack::getMinFrameCount(&minimum, AUDIO_STREAM_MUSIC, sampleRate) == OK) {
                frameCount = minimum * (bufferCount > 0 ? static_cast<size_t>(bufferCount) : 4) / 2;
            }
        }
        sp<AudioTrack> track = new AudioTrack();
        status_t err = track->set(AUDIO_STREAM_MUSIC, sampleRate, format, channelMask, frameCount, AUDIO_OUTPUT_FLAG_NONE,
                                  nullptr, 0, nullptr, false, mSession);
        if (err != OK || track->initCheck() != OK) return err != OK ? err : track->initCheck();
        // The start threshold (host choice; AOSP's AudioOutput leaves it at
        // the track's buffer, as AudioFlinger sets it). NuPlayer asks for a
        // 500 ms buffer, fills it at once and then drains again only after
        // half of it: with the default threshold the track presents nothing,
        // and NuPlayer's MediaClock has no audio anchor, until about 250 ms
        // after the buffer is full, and NuPlayer drops the pictures due before
        // (onDrainVideoQueue: more than 40 ms late); a device does the same.
        // Here the track starts once it holds one mixer period at its rate
        // (the output's frame count: what AudioFlinger's prepareTracks_l
        // asks of a ready track each cycle), as a client may ask with
        // setStartThresholdInFrames (API 31): its position counts from the
        // first frames written and its timestamps start as soon as the
        // server consumes them. NuPlayer's buffer and thresholds are
        // unchanged. A threshold of the minimum frame count (1928 frames)
        // started the track only with NuPlayer's second AAC buffer, which
        // the windows-2025 runner decoded 15-20 ms after the first (run
        // 49181223673): pictures shown before the sound anchored the clock
        // then drifted 53 ms from the rest. MEDIA-HOST.md, milestone 3.
        uint32_t afRate = 0;
        size_t afFrames = 0;
        if (AudioSystem::getOutputSamplingRate(&afRate, AUDIO_STREAM_MUSIC) == OK &&
            AudioSystem::getOutputFrameCount(&afFrames, AUDIO_STREAM_MUSIC) == OK && afRate > 0 && afFrames > 0) {
            track->setStartThresholdInFrames((afFrames * sampleRate + afRate - 1) / afRate);
        }
        {
            Mutex::Autolock lock(mTrackLock);
            track->setVolume(mLeft, mRight);
            mTrack = track;
        }
        mSampleRate = sampleRate;
        mChannels = channelCount;
        mFramesWritten = 0;
        mTimestampSeen = false;
        mStarted = false;
        event("open", 0, 0, track->getStartThresholdInFrames());
        return OK;
    }
    void setPlayerIId(int32_t) override {}
    status_t start() override {
        event("start");
        return mTrack != nullptr ? mTrack->start() : NO_INIT;
    }
    ssize_t write(const void* buffer, size_t size, bool blocking) override {
        if (mTrack == nullptr) return NO_INIT;
        if (!blocking) size = startAllowance(size);
        const ssize_t written = size ? mTrack->write(buffer, size, blocking) : 0;
        if (written > 0) {
            const uint64_t before = mFramesWritten;
            if (!before) event("first_write");
            mFramesWritten += static_cast<uint64_t>(written) / static_cast<uint64_t>(frameSize());
            // The clock NuPlayer anchors A/V sync on, every 0.25 s of sound
            // written (the first 40 samples; for the media tests).
            if (mSampleRate && mClockLines < 40 && before / (mSampleRate / 4) != mFramesWritten / (mSampleRate / 4)) {
                ++mClockLines;
                AudioTimestamp ts;
                uint32_t position = 0;
                const status_t tsResult = mTrack->getTimestamp(ts);
                mTrack->getPosition(&position);
                const int64_t nowUs = systemTime(SYSTEM_TIME_MONOTONIC) / 1000;
                const int64_t atUs = ts.mTime.tv_sec * 1000000LL + ts.mTime.tv_nsec / 1000;
                std::fprintf(stderr, "ANDRODOS_PLAYER_AUDIO_CLOCK written=%llu position=%u timestamp=%d ts_position=%u ts_age_us=%lld played_us=%lld at_us=%lld\n",
                             static_cast<unsigned long long>(mFramesWritten), position, tsResult, tsResult == OK ? ts.mPosition : 0,
                             tsResult == OK ? static_cast<long long>(nowUs - atUs) : -1LL,
                             static_cast<long long>(playedOutDurationUs(nowUs)), static_cast<long long>(nowUs));
                std::fflush(stderr);
            }
            mSegmentDigest.update(buffer, static_cast<size_t>(written));
            mSegmentBytes += static_cast<uint64_t>(written);
        }
        return written;
    }
    void stop() override {
        event("stop");
        if (mFramesWritten) mStarted = true;   // what follows without a flush is not a new run
        if (mTrack != nullptr) mTrack->stop();
    }
    void flush() override {
        if (mTrack == nullptr) return;
        event("flush");
        mTrack->flush();
        mFramesWritten = 0;
        mTimestampSeen = false;
        mStarted = false;
        endSegment();
    }
    void pause() override {
        event("pause");
        if (mTrack != nullptr) mTrack->pause();
    }
    void close() override {
        Mutex::Autolock lock(mTrackLock);
        mTrack.clear();
    }
    status_t setPlaybackRate(const AudioPlaybackRate& rate) override {
        return rate.mSpeed == 1.0f && rate.mPitch == 1.0f ? OK : BAD_VALUE;
    }
    status_t getPlaybackRate(AudioPlaybackRate* rate) override {
        *rate = AUDIO_PLAYBACK_RATE_DEFAULT;
        return OK;
    }
    media::VolumeShaper::Status applyVolumeShaper(const sp<media::VolumeShaper::Configuration>&,
                                                  const sp<media::VolumeShaper::Operation>&) override { return INVALID_OPERATION; }
    sp<media::VolumeShaper::State> getVolumeShaperState(int) override { return nullptr; }
    status_t setOutputDevice(audio_port_handle_t) override { return OK; }
    status_t getRoutedDeviceIds(DeviceIdVector& deviceIds) override {
        deviceIds.clear();
        return OK;
    }
    status_t enableAudioDeviceCallback(bool) override { return OK; }

private:
    static constexpr int64_t kStartedUs = 50000;
    // How much of a write a run of sound that has just started takes. NuPlayer
    // anchors its clock on a played position past the stream's encoder delay
    // (AAC: 21 ms), and tries to only when it begins to write a decoded
    // buffer, at most every 20 ms. A decoder that fills the whole buffer
    // (500 ms) before an accepted try leaves the clock without the sound's
    // anchor until half of it has played: the pictures then run for 250 ms on
    // the clock the first picture started, up to 80 ms from the sound, and
    // are shown out of step or dropped. So until NuPlayer has made that try
    // (getPlayedOutDurationUs), at most 100 ms are taken ahead of what has
    // played, and NuPlayer, which comes back after half of what is pending,
    // begins a buffer every 50 ms or sooner. (The limit used to end with the
    // first write after 25 ms had played, whether or not that write began a
    // buffer and the 20 ms were over: one windows-2025 run wrote the other
    // 400 ms 19 ms after a try that came too early. MEDIA-HOST.md.)
    size_t startAllowance(size_t size) const {
        if (mStarted || !mSampleRate) return size;
        uint32_t position = 0;
        if (mTrack->getPosition(&position) != OK) position = 0;
        const uint64_t limit = static_cast<uint64_t>(position) + mSampleRate / 10;
        const uint64_t room = mFramesWritten < limit ? limit - mFramesWritten : 0;
        return static_cast<size_t>(std::min<uint64_t>(size, room * static_cast<uint64_t>(frameSize())));
    }
    // Sink calls and start-up points with their time (CLOCK_MONOTONIC us),
    // the first 40 (for the media tests).
    void event(const char* what, uint32_t position = 0, int64_t serverStartUs = 0, ssize_t startThreshold = 0) const {
        if (mEventLines.fetch_add(1) >= 40) return;
        std::fprintf(stderr, "ANDRODOS_PLAYER_AUDIO_CLOCK event=%s written=%llu ts_position=%u server_start_us=%lld start_threshold=%lld at_us=%lld\n",
                     what, static_cast<unsigned long long>(mFramesWritten), position, static_cast<long long>(serverStartUs),
                     static_cast<long long>(startThreshold), static_cast<long long>(systemTime(SYSTEM_TIME_MONOTONIC) / 1000));
        std::fflush(stderr);
    }
    void endSegment() {
        if (!mSegmentBytes) return;
        ++mSegments;
        std::fprintf(stderr, "ANDRODOS_PLAYER_AUDIO session=%d segment=%u rate=%u channels=%d frames=%llu sha256=%s\n",
                     static_cast<int>(mSession), mSegments, mSampleRate, mChannels,
                     static_cast<unsigned long long>(mSegmentBytes / (2u * static_cast<unsigned>(mChannels > 0 ? mChannels : 1))),
                     mSegmentDigest.hex().c_str());
        std::fflush(stderr);
        mSegmentDigest = Sha256();
        mSegmentBytes = 0;
    }

    audio_session_t mSession;
    sp<AudioTrack> mTrack;
    uint32_t mSampleRate = 0;
    int mChannels = 2;
    Sha256 mSegmentDigest;
    uint64_t mSegmentBytes = 0;
    unsigned mSegments = 0;
    int mClockLines = 0;
    mutable std::atomic<int> mEventLines{0};
    mutable bool mTimestampSeen = false;
    mutable bool mStarted = false;  // NuPlayer anchored its clock on this run
    uint64_t mFramesWritten = 0;
    Mutex mTrackLock;   // setVolume comes from the app's thread
    float mLeft = 1.0f, mRight = 1.0f;
    std::atomic<audio_stream_type_t> mStreamType{AUDIO_STREAM_MUSIC};
};
}  // namespace

// At the player's setDataSource: the output opens now, while the player
// prepares, so that the sound starts with its first write, not after the
// pictures (which run ahead of it on the first one's clock until then).
sp<HostAudioSink> AndroDosCreateAudioSink(audio_session_t session) {
    androdos::audio::openOutput();
    return new HostAudioOutput(session);
}

}  // namespace android
