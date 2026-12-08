// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): libstagefright's MediaCodec as the original media JNI
// (android_media_MediaCodec.cpp) and libmediandk use it: the public API of
// frameworks/av media/libstagefright/include/media/stagefright/MediaCodec.h,
// same names, signatures and constants. On Android, MediaCodec drives a codec
// through CCodec and a Codec2 HAL service (IComponentStore over HIDL/AIDL),
// with ResourceManagerService, BatteryStats and Surface output. The host
// implementation (mediacodec/jni/media_codec.cpp) plays CCodec's role in the
// app's process: it drives the original Codec2 components of the platform
// component store (C2Store.cpp) directly, copying input into linear blocks and
// output out of them as CCodec's linear buffer modes do. Members are the
// host's (pimpl); only the public interface is libstagefright's.
#pragma once

#include <list>
#include <memory>
#include <string>
#include <vector>

#include <media/hardware/CryptoAPI.h>
#include <media/MediaCodecInfo.h>
#include <media/MediaMetrics.h>
#include <media/stagefright/CodecBase.h>
#include <media/stagefright/CodecErrorLog.h>
#include <media/stagefright/ResourceInfo.h>
#include <media/stagefright/foundation/AHandler.h>
#include <media/stagefright/foundation/AMessage.h>
#include <utils/Vector.h>

class C2Buffer;
class C2GraphicBlock;
class C2LinearBlock;

namespace android {

struct ABuffer;
struct AString;
struct ICrypto;
class MediaCodecBuffer;
struct PersistentSurface;
class RenderedFrameInfo;
class Surface;
class IGraphicBufferProducer;
namespace hardware {
class HidlMemory;
namespace cas::native::V1_0 {
struct IDescrambler;
}
}  // namespace hardware
using hardware::cas::native::V1_0::IDescrambler;

typedef WrapperObject<std::vector<AccessUnitInfo>> BufferInfosWrapper;
typedef WrapperObject<std::vector<std::unique_ptr<CodecCryptoInfo>>> CryptoInfosWrapper;

// FrameRenderTracker::Info (video frame rendering, which needs an output Surface).
struct FrameRenderTracker {
    struct Info;
};

struct MediaCodec : public AHandler {
    enum Domain { DOMAIN_UNKNOWN = 0, DOMAIN_VIDEO = 1, DOMAIN_AUDIO = 2, DOMAIN_IMAGE = 3 };
    enum ConfigureFlags {
        CONFIGURE_FLAG_ENCODE = 1,
        CONFIGURE_FLAG_USE_BLOCK_MODEL = 2,
        CONFIGURE_FLAG_USE_CRYPTO_ASYNC = 4,
        CONFIGURE_FLAG_DETACHED_SURFACE = 8,
    };
    enum BufferFlags {
        BUFFER_FLAG_SYNCFRAME = 1,
        BUFFER_FLAG_CODECCONFIG = 2,
        BUFFER_FLAG_EOS = 4,
        BUFFER_FLAG_PARTIAL_FRAME = 8,
        BUFFER_FLAG_MUXER_DATA = 16,
        BUFFER_FLAG_DECODE_ONLY = 32,
    };
    enum CVODegree { CVO_DEGREE_0 = 0, CVO_DEGREE_90 = 90, CVO_DEGREE_180 = 180, CVO_DEGREE_270 = 270 };
    enum {
        CB_INPUT_AVAILABLE = 1,
        CB_OUTPUT_AVAILABLE = 2,
        CB_ERROR = 3,
        CB_OUTPUT_FORMAT_CHANGED = 4,
        CB_RESOURCE_RECLAIMED = 5,
        CB_CRYPTO_ERROR = 6,
        CB_LARGE_FRAME_OUTPUT_AVAILABLE = 7,
        CB_METRICS_FLUSHED = 8,
        CB_REQUIRED_RESOURCES_CHANGED = 9,
    };

    static const pid_t kNoPid = -1;
    static const uid_t kNoUid = -1;

    static sp<MediaCodec> CreateByType(const sp<ALooper>& looper, const AString& mime, bool encoder, status_t* err = NULL,
                                       pid_t pid = kNoPid, uid_t uid = kNoUid);
    static sp<MediaCodec> CreateByType(const sp<ALooper>& looper, const AString& mime, bool encoder, status_t* err,
                                       pid_t pid, uid_t uid, sp<AMessage> format);
    static sp<MediaCodec> CreateByComponentName(const sp<ALooper>& looper, const AString& name, status_t* err = NULL,
                                                pid_t pid = kNoPid, uid_t uid = kNoUid);
    static sp<PersistentSurface> CreatePersistentInputSurface();
    static status_t getGloballyAvailableResources(std::vector<GlobalResourceInfo>& resources);

    status_t configure(const sp<AMessage>& format, const sp<Surface>& nativeWindow, const sp<ICrypto>& crypto, uint32_t flags);
    status_t configure(const sp<AMessage>& format, const sp<Surface>& nativeWindow, const sp<ICrypto>& crypto,
                       const sp<IDescrambler>& descrambler, uint32_t flags);
    status_t getRequiredResources(std::vector<InstanceResourceInfo>& resources);
    status_t releaseCrypto();
    status_t setCallback(const sp<AMessage>& callback);
    status_t setOnFrameRenderedNotification(const sp<AMessage>& notify);
    status_t setOnFirstTunnelFrameReadyNotification(const sp<AMessage>& notify);
    status_t createInputSurface(sp<IGraphicBufferProducer>* bufferProducer);
    status_t setInputSurface(const sp<PersistentSurface>& surface);
    status_t start();
    status_t stop();
    status_t reset();
    status_t release();
    status_t releaseAsync(const sp<AMessage>& notify);
    status_t flush();
    status_t queueInputBuffer(size_t index, size_t offset, size_t size, int64_t presentationTimeUs, uint32_t flags,
                              AString* errorDetailMsg = NULL);
    status_t queueInputBuffers(size_t index, size_t offset, size_t size, const sp<BufferInfosWrapper>& accessUnitInfo,
                               AString* errorDetailMsg = NULL);
    status_t queueSecureInputBuffer(size_t index, size_t offset, const CryptoPlugin::SubSample* subSamples, size_t numSubSamples,
                                    const uint8_t key[16], const uint8_t iv[16], CryptoPlugin::Mode mode,
                                    const CryptoPlugin::Pattern& pattern, int64_t presentationTimeUs, uint32_t flags,
                                    AString* errorDetailMsg = NULL);
    status_t queueSecureInputBuffers(size_t index, size_t offset, size_t size, const sp<BufferInfosWrapper>& accessUnitInfo,
                                     const sp<CryptoInfosWrapper>& cryptoInfos, AString* errorDetailMsg = NULL);
    status_t queueBuffer(size_t index, const std::shared_ptr<C2Buffer>& buffer, const sp<BufferInfosWrapper>& bufferInfos,
                         const sp<AMessage>& tunings, AString* errorDetailMsg = NULL);
    status_t queueEncryptedBuffer(size_t index, const sp<hardware::HidlMemory>& memory, size_t offset, size_t size,
                                  const sp<BufferInfosWrapper>& bufferInfos, const sp<CryptoInfosWrapper>& cryptoInfos,
                                  const sp<AMessage>& tunings, AString* errorDetailMsg = NULL);
    std::shared_ptr<C2Buffer> decrypt(const std::shared_ptr<C2Buffer>& buffer, const CryptoPlugin::SubSample* subSamples,
                                      size_t numSubSamples, const uint8_t key[16], const uint8_t iv[16], CryptoPlugin::Mode mode,
                                      const CryptoPlugin::Pattern& pattern);
    status_t dequeueInputBuffer(size_t* index, int64_t timeoutUs = 0ll);
    status_t dequeueOutputBuffer(size_t* index, size_t* offset, size_t* size, int64_t* presentationTimeUs, uint32_t* flags,
                                 int64_t timeoutUs = 0ll);
    status_t renderOutputBufferAndRelease(size_t index, int64_t timestampNs);
    status_t renderOutputBufferAndRelease(size_t index);
    status_t releaseOutputBuffer(size_t index);
    status_t signalEndOfInputStream();
    status_t getOutputFormat(sp<AMessage>* format) const;
    status_t getInputFormat(sp<AMessage>* format) const;
    status_t getInputBuffers(Vector<sp<MediaCodecBuffer>>* buffers) const;
    status_t getOutputBuffers(Vector<sp<MediaCodecBuffer>>* buffers) const;
    status_t getOutputBuffer(size_t index, sp<MediaCodecBuffer>* buffer);
    status_t getOutputFormat(size_t index, sp<AMessage>* format);
    status_t getInputBuffer(size_t index, sp<MediaCodecBuffer>* buffer);
    status_t setSurface(const sp<Surface>& nativeWindow);
    status_t detachOutputSurface();
    status_t requestIDRFrame();
    void requestActivityNotification(const sp<AMessage>& notify);
    status_t getName(AString* componentName) const;
    status_t getCodecInfo(sp<MediaCodecInfo>* codecInfo) const;
    status_t getMetrics(mediametrics_handle_t& reply);
    status_t setParameters(const sp<AMessage>& params);
    status_t querySupportedVendorParameters(std::vector<std::string>* names);
    status_t describeParameter(const std::string& name, CodecParameterDescriptor* desc);
    status_t subscribeToVendorParameters(const std::vector<std::string>& names);
    status_t unsubscribeFromVendorParameters(const std::vector<std::string>& names);

    static size_t CreateFramesRenderedMessage(const std::list<RenderedFrameInfo>& done, sp<AMessage>& msg);
    static size_t CreateFramesRenderedMessage(const std::list<FrameRenderTracker::Info>& done, sp<AMessage>& msg);
    static status_t CanFetchLinearBlock(const std::vector<std::string>& names, bool* isCompatible);
    static std::shared_ptr<C2LinearBlock> FetchLinearBlock(size_t capacity, const std::vector<std::string>& names);
    static status_t CanFetchGraphicBlock(const std::vector<std::string>& names, bool* isCompatible);
    static std::shared_ptr<C2GraphicBlock> FetchGraphicBlock(int32_t width, int32_t height, int32_t format, uint64_t usage,
                                                             const std::vector<std::string>& names);

    template <typename T>
    struct WrapperObject : public RefBase {
        WrapperObject(const T& v) : value(v) {}
        WrapperObject(T&& v) : value(std::move(v)) {}
        T value;
    };

    inline CodecErrorLog& getErrorLog() { return mErrorLog; }

    // The host codec (media_codec.cpp).
    struct Host;

protected:
    virtual ~MediaCodec();
    virtual void onMessageReceived(const sp<AMessage>& msg);

private:
    MediaCodec();
    std::unique_ptr<Host> mHost;
    CodecErrorLog mErrorLog;
};

}  // namespace android
