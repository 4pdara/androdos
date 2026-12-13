// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): the android::Parcel subset that original native code in
// the resource provider uses (libs/androidfw CursorWindow), over the engine's
// Parcel (art/windows/java/framework_parcel.cpp) through its exported
// primitives. The data layout is libbinder's: every write padded to four bytes,
// String8 as an int32 length, the bytes and a terminator. Binder is in-process
// only; no file descriptors are carried.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utils/Errors.h>
#include <utils/String8.h>

namespace android {
class Parcel {
public:
    explicit Parcel(int64_t native) : mNative(native) {}
    // A Parcel made by native code for a reply that stays in this process
    // (the media metrics readers): no Java Parcel behind it, so it holds no data.
    Parcel() : mNative(0) {}
    // Media milestone 3 (libmedia's MediaPlayer, NuPlayer): the size of the
    // data, which they read for their logs, and appending another Parcel's
    // data, which MediaPlayer does to keep the audio attributes an app sets
    // with setParameter. Neither is tracked by this bridge: the size reads 0
    // and an append is refused (MediaPlayer then keeps no attributes).
    size_t dataSize() const { return 0; }
    status_t appendFrom(const Parcel*, size_t, size_t) { return INVALID_OPERATION; }
    // The writes NuPlayer makes into the reply of MediaPlayer.invoke (the
    // track list: 64-bit values, UTF-16 strings, byte arrays) in libbinder's
    // layout. A native Parcel holds no data (its writes fail with
    // NO_MEMORY): NuPlayer builds one only for timed text and DRM
    // information events, which this engine reports without their data;
    // their read-back position is always 0.
    status_t writeInt64(int64_t value) { return writeRaw(&value, sizeof(value)); }
    status_t writeFloat(float value) { return writeRaw(&value, sizeof(value)); }
    status_t write(const void* data, size_t length) { return writeRaw(data, length); }
    template <typename S16>
    status_t writeString16(const S16& value) {
        const size_t length = value.size();
        if (length > INT32_MAX / 2 - 1) return BAD_VALUE;
        status_t status = writeInt32(static_cast<int32_t>(length));
        if (status != OK) return status;
        auto* at = static_cast<char16_t*>(writeInplace((length + 1) * sizeof(char16_t)));
        if (!at) return NO_MEMORY;
        std::memcpy(at, value.c_str(), length * sizeof(char16_t));
        at[length] = 0;
        return OK;
    }
    status_t writeByteArray(size_t length, const uint8_t* bytes) {
        if (length > INT32_MAX) return BAD_VALUE;
        status_t status = writeInt32(static_cast<int32_t>(length));
        return status == OK && length ? writeRaw(bytes, length) : status;
    }
    status_t setData(const uint8_t*, size_t) { return mNative ? INVALID_OPERATION : NO_MEMORY; }
    void freeData() {}
    size_t dataPosition() const { return 0; }
    // Moves the read and write position of the Java Parcel behind this one
    // (the engine's Parcel; a native Parcel has none).
    void setDataPosition(size_t position) const;
    size_t objectsCount() const { return 0; }
    const uint8_t* data() const { return nullptr; }
    status_t writeInt32(int32_t value) { return writeRaw(&value, sizeof(value)); }
    status_t writeUint32(uint32_t value) { return writeRaw(&value, sizeof(value)); }
    status_t writeBool(bool value) { return writeInt32(value ? 1 : 0); }
    status_t writeString8(const String8& value) {
        const size_t length = value.size();
        if (length > INT32_MAX - 1) return BAD_VALUE;
        status_t status = writeInt32(static_cast<int32_t>(length));
        if (status != OK) return status;
        auto* at = static_cast<char*>(writeInplace(length + 1));
        if (!at) return NO_MEMORY;
        std::memcpy(at, value.c_str(), length);
        at[length] = 0;
        return OK;
    }
    // Space for length bytes in the parcel (padded), as libbinder's writeInplace.
    void* writeInplace(size_t length);
    status_t writeDupFileDescriptor(int) { return FDS_NOT_ALLOWED; }
    status_t read(void* out, size_t length) const;
    status_t readInt32(int32_t* value) const { return read(value, sizeof(*value)); }
    status_t readUint32(uint32_t* value) const { return read(value, sizeof(*value)); }
    status_t readBool(bool* value) const {
        int32_t raw = 0;
        status_t status = readInt32(&raw);
        if (status == OK) *value = raw != 0;
        return status;
    }
    status_t readString8(String8* value) const;
    // libbinder's value-returning reads (0 when nothing is left).
    int32_t readInt32() const { int32_t value = 0; return readInt32(&value) == OK ? value : 0; }
    uint32_t readUint32() const { uint32_t value = 0; return readUint32(&value) == OK ? value : 0; }
    int readFileDescriptor() const { return -1; }

private:
    status_t writeRaw(const void* data, size_t length) {
        void* at = writeInplace(length);
        if (!at) return NO_MEMORY;
        std::memcpy(at, data, length);
        return OK;
    }
    int64_t mNative;
};
}  // namespace android
