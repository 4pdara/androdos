#pragma once
// libbinder_ndk's AIBinder_getCallingUid, which the WAV and FLAC extractors
// read to decide whether they run inside the media server (AID_MEDIA: wide
// PCM as float). Here the extractors run in the app's process with no Binder
// transaction, so the caller is the app itself: an application uid
// (AID_APP_START), never AID_MEDIA.
#include <sys/types.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
static inline uint32_t AIBinder_getCallingUid(void) { return 10000; }
static inline int32_t AIBinder_getCallingPid(void) { return 0; }
#ifdef __cplusplus
}
#endif
