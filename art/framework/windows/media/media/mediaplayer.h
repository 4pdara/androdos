#pragma once
// libmedia's mediaplayer.h, the MediaPlayer client of the media.player
// service (IMediaPlayer and its Binder interfaces). MediaPlayer is the next
// media milestone (MEDIA-HOST.md); the extractor front end includes this
// header for the track types of mediaplayer_common.h (original) and reaches
// the media source types through it. Those are what remain here.
#include <arpa/inet.h>
#include <string>
#include <binder/IMemory.h>
#include <media/AudioResamplerPublic.h>
#include <media/BufferingSettings.h>
#include <media/mediaplayer_common.h>
#include <media/stagefright/MediaSource.h>
#include <utils/KeyedVector.h>
#include <utils/String8.h>
