// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The Binder side of libmedia's media interfaces (IMediaExtractor.cpp,
// IMediaSource.cpp, IDataSource.cpp on Android): their Bn classes unmarshal
// transactions from other processes. Here the extractors live in the app's
// process (binder/IInterface.h) and are only called directly, so no
// transaction ever arrives; the remote media server registries
// (registerMediaExtractor/registerMediaSource, for dumpsys of
// media.extractor) have nothing to record.
#include <android/IDataSource.h>
#include <android/IMediaExtractor.h>
#include <media/IMediaCodecList.h>
#include <media/IMediaSource.h>
#include <media/stagefright/MediaBufferGroup.h>

namespace android {

status_t BnDataSource::onTransact(uint32_t, const Parcel&, Parcel*, uint32_t) { return UNKNOWN_TRANSACTION; }

status_t BnMediaExtractor::onTransact(uint32_t, const Parcel&, Parcel*, uint32_t) { return UNKNOWN_TRANSACTION; }

status_t BnMediaCodecList::onTransact(uint32_t, const Parcel&, Parcel*, uint32_t) { return UNKNOWN_TRANSACTION; }

BnMediaSource::BnMediaSource() : mBuffersSinceStop(0) {}

BnMediaSource::~BnMediaSource() {}

status_t BnMediaSource::onTransact(uint32_t, const Parcel&, Parcel*, uint32_t) { return UNKNOWN_TRANSACTION; }

void registerMediaExtractor(const sp<IMediaExtractor>&, const sp<DataSource>&, const char*) {}

void registerMediaSource(const sp<IMediaExtractor>&, const sp<IMediaSource>&) {}

}  // namespace android
