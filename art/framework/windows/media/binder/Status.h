// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): the android::binder::Status subset that the original
// audio JNI (android_media_AudioTrackCallback.cpp) returns. There is no
// cross-process Binder: a status is an OK flag and a status_t.
#pragma once
#include <utils/Errors.h>

namespace android::binder {
class Status {
public:
    static Status ok() { return Status(OK); }
    static Status fromStatusT(status_t status) { return Status(status); }
    bool isOk() const { return mStatus == OK; }
    status_t transactionError() const { return mStatus; }
private:
    explicit Status(status_t status) : mStatus(status) {}
    status_t mStatus;
};
}  // namespace android::binder
