// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): the media::VolumeShaper types (frameworks/av
// include/media/VolumeShaper.h) that the original JNI converts to and from
// Java (android_media_VolumeShaper.h). The values and the curve are kept as
// given; the host mixer does not apply volume shapers yet, so the host
// AudioTrack answers applyVolumeShaper with INVALID_OPERATION, as a device's
// AudioFlinger does for a track that cannot run them.
#pragma once
#include <map>
#include <string>
#include <utils/Errors.h>
#include <utils/RefBase.h>

namespace android::media {
class VolumeShaper {
public:
    using S = float;
    using T = float;
    using Status = status_t;

    class Configuration : public std::map<S, T>, public RefBase {
    public:
        enum Type : int32_t { TYPE_ID = 0, TYPE_SCALE = 1 };
        enum OptionFlag : int32_t {
            OPTION_FLAG_NONE = 0,
            OPTION_FLAG_VOLUME_IN_DBFS = (1 << 0),
            OPTION_FLAG_CLOCK_TIME = (1 << 1),
            OPTION_FLAG_ALL = (OPTION_FLAG_VOLUME_IN_DBFS | OPTION_FLAG_CLOCK_TIME),
        };
        enum InterpolatorType : int32_t {
            INTERPOLATOR_TYPE_STEP = 0,
            INTERPOLATOR_TYPE_LINEAR = 1,
            INTERPOLATOR_TYPE_CUBIC = 2,
            INTERPOLATOR_TYPE_CUBIC_MONOTONIC = 3,
        };
        void setType(Type type) { mType = type; }
        Type getType() const { return mType; }
        void setId(int id) { mId = id; }
        int getId() const { return mId; }
        void setOptionFlags(OptionFlag flags) { mOptionFlags = flags; }
        OptionFlag getOptionFlags() const { return mOptionFlags; }
        void setDurationMs(double durationMs) { mDurationMs = durationMs; }
        double getDurationMs() const { return mDurationMs; }
        void setInterpolatorType(InterpolatorType type) { mInterpolatorType = type; }
        InterpolatorType getInterpolatorType() const { return mInterpolatorType; }
        std::string toString() const { return "VolumeShaper::Configuration"; }
    private:
        Type mType = TYPE_SCALE;
        int mId = -1;
        OptionFlag mOptionFlags = OPTION_FLAG_NONE;
        double mDurationMs = 1000.;
        InterpolatorType mInterpolatorType = INTERPOLATOR_TYPE_CUBIC;
    };

    class Operation : public RefBase {
    public:
        enum Flag : int32_t {
            FLAG_NONE = 0,
            FLAG_REVERSE = (1 << 0),
            FLAG_TERMINATE = (1 << 1),
            FLAG_JOIN = (1 << 2),
            FLAG_DELAY = (1 << 3),
            FLAG_CREATE_IF_NECESSARY = (1 << 4),
            FLAG_ALL = (FLAG_REVERSE | FLAG_TERMINATE | FLAG_JOIN | FLAG_DELAY | FLAG_CREATE_IF_NECESSARY),
        };
        Operation(Flag flags, int replaceId, S xOffset)
            : mFlags(flags), mReplaceId(replaceId), mXOffset(xOffset) {}
        Flag getFlags() const { return mFlags; }
        int getReplaceId() const { return mReplaceId; }
        S getXOffset() const { return mXOffset; }
        std::string toString() const { return "VolumeShaper::Operation"; }
    private:
        Flag mFlags;
        int mReplaceId;
        S mXOffset;
    };

    class State : public RefBase {
    public:
        State(T volume, S xOffset) : mVolume(volume), mXOffset(xOffset) {}
        T getVolume() const { return mVolume; }
        S getXOffset() const { return mXOffset; }
    private:
        T mVolume;
        S mXOffset;
    };
};
}  // namespace android::media
