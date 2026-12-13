#pragma once
// libstagefright's MediaSync.h as the media JNI includes it here
// (art/framework/MEDIA-HOST.md, milestone 3). android_media_SyncParams.h
// includes it for AVSyncSettings (media/AVSyncSettings.h, original), which
// MediaPlayer.setSyncParams and getSyncParams convert. The MediaSync class
// itself (android.media.MediaSync, a BufferQueue consumer of its own) is not
// provided: its JNI registration is empty (jni/media_jni.cpp), so the
// class's natives are absent as on a device without it.
#include <media/AVSyncSettings.h>
#include <media/AudioResamplerPublic.h>
