#pragma once
// libmediaplayerservice's MediaPlayerInterface.h as libstagefright's Utils
// names it: sendMetaDataToHal() passes track metadata to a MediaPlayer
// AudioSink for offloaded playback. MediaPlayer (NuPlayer) is the next media
// milestone (MEDIA-HOST.md); until then only the AudioSink's parameter
// setter that Utils.cpp calls is declared, and nothing creates a sink. The
// includes and the channel-mask constant are the original header's, which
// libstagefright's Utils relies on.
#include <sys/types.h>
#include <utils/Errors.h>
#include <utils/KeyedVector.h>
#include <utils/String8.h>
#include <utils/RefBase.h>
#include <media/mediaplayer.h>
#include <media/AudioContainers.h>
#include <media/AudioResamplerPublic.h>
#include <media/AudioSystem.h>
#include <media/AudioTimestamp.h>
#include <media/AVSyncSettings.h>
#include <media/BufferingSettings.h>
#include <media/stagefright/MetaData.h>
#define CHANNEL_MASK_USE_CHANNEL_ORDER AUDIO_CHANNEL_NONE
namespace android {
class MediaPlayerBase : public RefBase {
public:
    class AudioSink : public RefBase {
    public:
        virtual status_t setParameters(const String8& keyValuePairs) = 0;
    };
};
}  // namespace android
