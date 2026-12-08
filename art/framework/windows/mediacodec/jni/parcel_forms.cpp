// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The Parcel forms of AMessage and AString. libstagefright_foundation has
// them in its platform variant, for Binder transactions (libmedia's
// MediaCodecInfo marshals codec lists to apps through the media.player
// service); the APEX variant built here (MEDIA-HOST.md) has none. MediaCodecInfo
// is compiled as the platform library it is and calls these only to
// marshal across processes, which never happens in this process: a message
// read from a Parcel is empty and nothing is written.
#include <binder/Parcel.h>
#include <media/stagefright/foundation/AMessage.h>
#include <media/stagefright/foundation/AString.h>

namespace android {
sp<AMessage> AMessage::FromParcel(const Parcel&, size_t) { return new AMessage; }
void AMessage::writeToParcel(Parcel*) const {}
AString AString::FromParcel(const Parcel&) { return AString(); }
status_t AString::writeToParcel(Parcel*) const { return OK; }
}  // namespace android
