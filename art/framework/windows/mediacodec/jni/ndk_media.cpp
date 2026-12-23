// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libmediandk.so for apps' ELF libraries (art/windows/NDK-HOST.md, "The rest of
// the NDK's system libraries"): System V entry points over the original
// NdkMediaFormat.cpp, NdkMediaExtractor.cpp, NdkMediaCodec.cpp and
// NdkMediaDataSource.cpp of this archive, and the AMEDIAFORMAT_KEY_* variables
// themselves. What differs from the originals:
//   - callbacks go to the app's System V functions, on a thread that entered
//     its C library;
//   - a descriptor is one of the app's native code (AndroDosArtVmAppFile);
//   - an ANativeWindow is a window over a compositor queue (app_gl.cpp), which
//     the codec gets as its Surface, and a codec's input Surface goes back so;
//   - AMediaMuxer_* is over the same MediaMuxer as android.media.MediaMuxer;
//   - there is no DRM plugin and no crypto scheme, as MediaDrm answers in Java:
//     AMediaDrm_createByUUID and AMediaCrypto_new give NULL.
// AImage* and AImageReader* are the resource module's (ndk_image_reader.cpp).
#include <android_runtime/AndroidRuntime.h>
#include <gui/Surface.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaCrypto.h>
#include <media/NdkMediaDataSource.h>
#include <media/NdkMediaDrm.h>
#include <media/NdkMediaErrorPriv.h>
#include <media/NdkMediaExtractor.h>
#include <media/NdkMediaFormat.h>
#include <media/NdkMediaFormatPriv.h>
#include <media/NdkMediaMuxer.h>
#include <media/stagefright/MediaMuxer.h>
#include <media/stagefright/foundation/ABuffer.h>
#include <media/stagefright/foundation/AMessage.h>
#include <windows.h>
#include <fcntl.h>
#include <io.h>

#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include "framework_gpu.h"
#include "host_surface.h"
#include "ndk_graphics.h"
#include "texture_queue.h"

using namespace android;

extern "C" void AndroDosMediaHostDescriptors(bool host);  // guest_fd.cpp
extern "C" media_status_t AndroDosNdkExtractorSetDataSourceFd(AMediaExtractor*, int fd, off64_t offset, off64_t length);
void AndroDosMediaHostReady(JavaVM* vm);  // media_jni.cpp

namespace {
// The original function F behind the System V convention.
template <auto F> struct SystemV;
template <typename R, typename... A, R (*F)(A...)> struct SystemV<F> {
    static SYSV R call(A... a) { return F(a...); }
};

void enter_elf_thread() {
    using Enter = void (*)();
    static const Enter enter = [] {
        HMODULE vm = GetModuleHandleW(L"AndroDosArtVm.dll");
        return vm ? reinterpret_cast<Enter>(reinterpret_cast<void*>(GetProcAddress(vm, "AndroDosArtVmEnterElfThread"))) : nullptr;
    }();
    if (enter) enter();
}

// ---- Descriptors: a C runtime descriptor over a new handle to the file, or -1.
class AppFile {
public:
    explicit AppFile(int fd, bool write) {
        using File = HANDLE (*)(int);
        static const File file = [] {
            HMODULE vm = GetModuleHandleW(L"AndroDosArtVm.dll");
            return vm ? reinterpret_cast<File>(reinterpret_cast<void*>(GetProcAddress(vm, "AndroDosArtVmAppFile"))) : nullptr;
        }();
        HANDLE handle = file ? file(fd) : nullptr;
        if (handle) mFd = _open_osfhandle(reinterpret_cast<intptr_t>(handle), (write ? _O_RDWR : _O_RDONLY) | _O_BINARY);
        if (handle && mFd < 0) CloseHandle(handle);
        AndroDosMediaHostDescriptors(true);
    }
    ~AppFile() {
        AndroDosMediaHostDescriptors(false);
        if (mFd >= 0) _close(mFd);
    }
    AppFile(const AppFile&) = delete;
    AppFile& operator=(const AppFile&) = delete;
    int get() const { return mFd; }
private:
    int mFd = -1;
};
SYSV media_status_t extractor_set_fd(AMediaExtractor* extractor, int fd, int64_t offset, int64_t length) {
    AppFile file(fd, false);
    return AndroDosNdkExtractorSetDataSourceFd(extractor, file.get(), offset, length);
}

// ---- AMediaDataSource: the app's functions behind this module's.
struct DataSource {
    void* userdata = nullptr;
    ssize_t (SYSV* read)(void*, int64_t, void*, size_t) = nullptr;
    ssize_t (SYSV* size)(void*) = nullptr;
    void (SYSV* close)(void*) = nullptr;
    ssize_t (SYSV* available)(void*, int64_t) = nullptr;
};
std::mutex sources_lock;
std::map<AMediaDataSource*, std::unique_ptr<DataSource>>& sources() {
    static auto* all = new std::map<AMediaDataSource*, std::unique_ptr<DataSource>>;
    return *all;
}
// Null for a source of AMediaDataSource_newUri, whose functions are its own.
DataSource* source_of(AMediaDataSource* source) {
    std::lock_guard<std::mutex> hold(sources_lock);
    const auto found = sources().find(source);
    return found == sources().end() ? nullptr : found->second.get();
}
ssize_t source_read(void* data, off64_t offset, void* buffer, size_t size) {
    enter_elf_thread();
    auto* source = static_cast<DataSource*>(data);
    return source->read(source->userdata, offset, buffer, size);
}
ssize_t source_size(void* data) {
    enter_elf_thread();
    auto* source = static_cast<DataSource*>(data);
    return source->size(source->userdata);
}
void source_close(void* data) {
    enter_elf_thread();
    auto* source = static_cast<DataSource*>(data);
    source->close(source->userdata);
}
ssize_t source_available(void* data, off64_t offset) {
    enter_elf_thread();
    auto* source = static_cast<DataSource*>(data);
    return source->available(source->userdata, offset);
}
SYSV AMediaDataSource* source_new() {
    AMediaDataSource* source = AMediaDataSource_new();
    if (!source) return nullptr;
    auto own = std::make_unique<DataSource>();
    AMediaDataSource_setUserdata(source, own.get());
    std::lock_guard<std::mutex> hold(sources_lock);
    sources()[source] = std::move(own);
    return source;
}
SYSV void source_delete(AMediaDataSource* source) {
    AMediaDataSource_delete(source);
    std::lock_guard<std::mutex> hold(sources_lock);
    sources().erase(source);
}
SYSV void source_set_userdata(AMediaDataSource* source, void* userdata) { if (auto* own = source_of(source)) own->userdata = userdata; }
SYSV void source_set_read(AMediaDataSource* source, decltype(DataSource::read) read) {
    if (auto* own = source_of(source)) { own->read = read; AMediaDataSource_setReadAt(source, read ? source_read : nullptr); }
}
SYSV void source_set_size(AMediaDataSource* source, decltype(DataSource::size) size) {
    if (auto* own = source_of(source)) { own->size = size; AMediaDataSource_setGetSize(source, size ? source_size : nullptr); }
}
SYSV void source_set_close(AMediaDataSource* source, decltype(DataSource::close) close) {
    if (auto* own = source_of(source)) { own->close = close; AMediaDataSource_setClose(source, close ? source_close : nullptr); }
}
SYSV void source_set_available(AMediaDataSource* source, decltype(DataSource::available) available) {
    if (auto* own = source_of(source)) { own->available = available; AMediaDataSource_setGetAvailableSize(source, available ? source_available : nullptr); }
}

// ---- AMediaCodec's callbacks. The app's functions stay until the codec is
// deleted: one that is being called may be replaced meanwhile.
struct AppCallbacks {  // AMediaCodecOnAsyncNotifyCallback
    void (SYSV* input)(AMediaCodec*, void*, int32_t);
    void (SYSV* output)(AMediaCodec*, void*, int32_t, AMediaCodecBufferInfo*);
    void (SYSV* format)(AMediaCodec*, void*, AMediaFormat*);
    void (SYSV* error)(AMediaCodec*, void*, media_status_t, int32_t, const char*);
};
struct Notified { AppCallbacks callbacks{}; void (SYSV* rendered)(AMediaCodec*, void*, int64_t, int64_t) = nullptr; void* userdata = nullptr; };
std::mutex codecs_lock;
std::multimap<AMediaCodec*, std::unique_ptr<Notified>>& notified() {
    static auto* all = new std::multimap<AMediaCodec*, std::unique_ptr<Notified>>;
    return *all;
}
Notified* keep(AMediaCodec* codec, std::unique_ptr<Notified> one) {
    std::lock_guard<std::mutex> hold(codecs_lock);
    return notified().emplace(codec, std::move(one))->second.get();
}
void on_input(AMediaCodec* codec, void* data, int32_t index) {
    enter_elf_thread();
    auto* to = static_cast<Notified*>(data);
    to->callbacks.input(codec, to->userdata, index);
}
void on_output(AMediaCodec* codec, void* data, int32_t index, AMediaCodecBufferInfo* info) {
    enter_elf_thread();
    auto* to = static_cast<Notified*>(data);
    to->callbacks.output(codec, to->userdata, index, info);
}
void on_format(AMediaCodec* codec, void* data, AMediaFormat* format) {
    enter_elf_thread();
    auto* to = static_cast<Notified*>(data);
    to->callbacks.format(codec, to->userdata, format);
}
void on_error(AMediaCodec* codec, void* data, media_status_t error, int32_t action, const char* detail) {
    enter_elf_thread();
    auto* to = static_cast<Notified*>(data);
    to->callbacks.error(codec, to->userdata, error, action, detail);
}
void on_rendered(AMediaCodec* codec, void* data, int64_t media_us, int64_t system_ns) {
    enter_elf_thread();
    auto* to = static_cast<Notified*>(data);
    to->rendered(codec, to->userdata, media_us, system_ns);
}
SYSV media_status_t codec_set_callbacks(AMediaCodec* codec, AppCallbacks callbacks, void* userdata) {
    AMediaCodecOnAsyncNotifyCallback ours{};
    Notified* to = nullptr;
    if (callbacks.input || callbacks.output || callbacks.format || callbacks.error) {
        auto one = std::make_unique<Notified>();
        one->callbacks = callbacks;
        one->userdata = userdata;
        to = keep(codec, std::move(one));
        if (callbacks.input) ours.onAsyncInputAvailable = on_input;
        if (callbacks.output) ours.onAsyncOutputAvailable = on_output;
        if (callbacks.format) ours.onAsyncFormatChanged = on_format;
        if (callbacks.error) ours.onAsyncError = on_error;
    }
    return AMediaCodec_setAsyncNotifyCallback(codec, ours, to);
}
SYSV media_status_t codec_set_rendered(AMediaCodec* codec, decltype(Notified::rendered) callback, void* userdata) {
    if (!callback) return AMediaCodec_setOnFrameRenderedCallback(codec, nullptr, nullptr);
    auto one = std::make_unique<Notified>();
    one->rendered = callback;
    one->userdata = userdata;
    return AMediaCodec_setOnFrameRenderedCallback(codec, on_rendered, keep(codec, std::move(one)));
}
SYSV media_status_t codec_delete(AMediaCodec* codec) {
    const media_status_t status = AMediaCodec_delete(codec);
    std::lock_guard<std::mutex> hold(codecs_lock);
    notified().erase(codec);
    return status;
}
// off_t is 64 bits in the app and 32 in this module's NdkMediaCodec.cpp.
bool buffer_offset(int64_t offset) { return offset >= 0 && offset <= std::numeric_limits<int32_t>::max(); }
SYSV media_status_t codec_queue(AMediaCodec* codec, size_t index, int64_t offset, size_t size, uint64_t time, uint32_t flags) {
    return buffer_offset(offset) ? AMediaCodec_queueInputBuffer(codec, index, static_cast<off_t>(offset), size, time, flags) : AMEDIA_ERROR_INVALID_PARAMETER;
}
SYSV media_status_t codec_queue_secure(AMediaCodec* codec, size_t index, int64_t offset, AMediaCodecCryptoInfo* info, uint64_t time, uint32_t flags) {
    return buffer_offset(offset) ? AMediaCodec_queueSecureInputBuffer(codec, index, static_cast<off_t>(offset), info, time, flags) : AMEDIA_ERROR_INVALID_PARAMETER;
}

// ---- Surfaces.
// The app's window as a codec's output Surface; null for a window that is gone.
sp<Surface> surface_of(ANativeWindow* window) {
    sp<HostSurfaceProducer> producer = HostSurfaceProducer::FromQueue(AndroDosQueueOfWindow(window));
    return producer != nullptr ? sp<Surface>::make(producer, true) : nullptr;
}
SYSV media_status_t codec_configure(AMediaCodec* codec, const AMediaFormat* format, ANativeWindow* window, AMediaCrypto* crypto, uint32_t flags) {
    const sp<Surface> surface = window ? surface_of(window) : nullptr;
    if (window && surface == nullptr) return AMEDIA_ERROR_INVALID_PARAMETER;
    return AMediaCodec_configure(codec, format, surface.get(), crypto, flags);
}
SYSV media_status_t codec_set_output(AMediaCodec* codec, ANativeWindow* window) {
    const sp<Surface> surface = window ? surface_of(window) : nullptr;
    return surface != nullptr ? AMediaCodec_setOutputSurface(codec, surface.get()) : AMEDIA_ERROR_INVALID_PARAMETER;
}
// A codec's input Surface as a window of the app, which has the only reference.
ANativeWindow* window_of(ANativeWindow* made) {
    const auto producer = static_cast<Surface*>(made)->getIGraphicBufferProducer();
    void* queue = producer != nullptr ? producer->hostQueue() : nullptr;
    void* own = queue ? AndroDosWindowBridge()->retain(queue) : nullptr;
    return own ? AndroDosWindowOfQueue(own) : nullptr;
}
void drop(ANativeWindow* made) { static_cast<Surface*>(made)->decStrong(reinterpret_cast<void*>(ANativeWindow_acquire)); }
SYSV media_status_t codec_input_surface(AMediaCodec* codec, ANativeWindow** out) {
    if (!codec || !out) return AMEDIA_ERROR_INVALID_PARAMETER;
    *out = nullptr;
    ANativeWindow* made = nullptr;
    const media_status_t status = AMediaCodec_createInputSurface(codec, &made);
    if (status != AMEDIA_OK) return status;
    *out = window_of(made);
    drop(made);
    return *out ? AMEDIA_OK : AMEDIA_ERROR_UNKNOWN;
}
// The windows of persistent input Surfaces with the Surface each stands for.
// Neither ends before the process: a window's end is not told here.
std::map<ANativeWindow*, ANativeWindow*>& persistent() {
    static auto* all = new std::map<ANativeWindow*, ANativeWindow*>;
    return *all;
}
SYSV media_status_t codec_persistent_surface(ANativeWindow** out) {
    if (!out) return AMEDIA_ERROR_INVALID_PARAMETER;
    *out = nullptr;
    ANativeWindow* made = nullptr;
    const media_status_t status = AMediaCodec_createPersistentInputSurface(&made);
    if (status != AMEDIA_OK) return status;
    ANativeWindow* window = window_of(made);
    if (!window) return AMEDIA_ERROR_UNKNOWN;
    AndroDosAcquireWindow(window);
    std::lock_guard<std::mutex> hold(codecs_lock);
    persistent()[window] = made;
    *out = window;
    return AMEDIA_OK;
}
SYSV media_status_t codec_set_input(AMediaCodec* codec, ANativeWindow* window) {
    ANativeWindow* made = nullptr;
    {
        std::lock_guard<std::mutex> hold(codecs_lock);
        const auto found = persistent().find(window);
        if (found != persistent().end()) made = found->second;
    }
    return codec && made ? AMediaCodec_setInputSurface(codec, made) : AMEDIA_ERROR_INVALID_PARAMETER;
}

// ---- AMediaMuxer (frameworks/av/media/ndk/NdkMediaMuxer.cpp).
struct Muxer { sp<MediaMuxer> muxer; };
SYSV Muxer* muxer_new(int fd, int32_t format) {
    AppFile file(fd, true);
    if (file.get() < 0) return nullptr;
    sp<MediaMuxer> made = MediaMuxer::create(file.get(), static_cast<MediaMuxer::OutputFormat>(format));
    return made != nullptr ? new Muxer{made} : nullptr;
}
SYSV Muxer* muxer_append(int, int32_t) { return nullptr; }  // appending to a file is not served
SYSV media_status_t muxer_delete(Muxer* muxer) { delete muxer; return AMEDIA_OK; }
SYSV media_status_t muxer_location(Muxer* muxer, float latitude, float longitude) {
    return translate_error(muxer->muxer->setLocation(static_cast<int>(latitude * 10000), static_cast<int>(longitude * 10000)));
}
SYSV media_status_t muxer_orientation(Muxer* muxer, int degrees) { return translate_error(muxer->muxer->setOrientationHint(degrees)); }
SYSV ssize_t muxer_add_track(Muxer* muxer, const AMediaFormat* format) {
    sp<AMessage> message;
    AMediaFormat_getFormat(format, &message);
    const ssize_t track = muxer->muxer->addTrack(message);
    return track >= 0 ? track : translate_error(static_cast<status_t>(track));
}
SYSV media_status_t muxer_start(Muxer* muxer) { return translate_error(muxer->muxer->start()); }
SYSV media_status_t muxer_stop(Muxer* muxer) { return translate_error(muxer->muxer->stop()); }
SYSV media_status_t muxer_write(Muxer* muxer, size_t track, const uint8_t* data, const AMediaCodecBufferInfo* info) {
    const sp<ABuffer> buffer = new ABuffer(const_cast<uint8_t*>(data) + info->offset, info->size);
    return translate_error(muxer->muxer->writeSampleData(buffer, track, info->presentationTimeUs, info->flags));
}
SYSV ssize_t muxer_track_count(Muxer* muxer) { return muxer->muxer->getTrackCount(); }
SYSV AMediaFormat* muxer_track_format(Muxer* muxer, size_t track) {
    sp<AMessage> message = muxer->muxer->getTrackFormat(track);
    return message != nullptr ? AMediaFormat_fromMsg(&message) : nullptr;
}

// ---- No DRM: what the originals answer for the NULL objects they give.
SYSV bool no_scheme(const uint8_t*, const char*) { return false; }
SYSV void* no_object() { return nullptr; }
SYSV void no_release(void*) {}
SYSV media_status_t no_drm() { return AMEDIA_ERROR_INVALID_OBJECT; }

#define MEDIA_FUNCTIONS(X) \
    X(AMediaCodecActionCode_isRecoverable) X(AMediaCodecActionCode_isTransient) X(AMediaCodecCryptoInfo_delete) \
    X(AMediaCodecCryptoInfo_getClearBytes) X(AMediaCodecCryptoInfo_getEncryptedBytes) X(AMediaCodecCryptoInfo_getIV) \
    X(AMediaCodecCryptoInfo_getKey) X(AMediaCodecCryptoInfo_getMode) X(AMediaCodecCryptoInfo_getNumSubSamples) \
    X(AMediaCodecCryptoInfo_new) X(AMediaCodecCryptoInfo_setPattern) X(AMediaCodec_createCodecByName) \
    X(AMediaCodec_createDecoderByType) X(AMediaCodec_createEncoderByType) X(AMediaCodec_dequeueInputBuffer) \
    X(AMediaCodec_dequeueOutputBuffer) X(AMediaCodec_flush) X(AMediaCodec_getBufferFormat) \
    X(AMediaCodec_getInputBuffer) X(AMediaCodec_getInputFormat) X(AMediaCodec_getName) X(AMediaCodec_getOutputBuffer) \
    X(AMediaCodec_getOutputFormat) X(AMediaCodec_releaseCrypto) X(AMediaCodec_releaseName) \
    X(AMediaCodec_releaseOutputBuffer) X(AMediaCodec_releaseOutputBufferAtTime) X(AMediaCodec_setParameters) \
    X(AMediaCodec_signalEndOfInputStream) X(AMediaCodec_start) X(AMediaCodec_stop) X(AMediaExtractor_advance) \
    X(AMediaExtractor_delete) X(AMediaExtractor_getCachedDuration) X(AMediaExtractor_getFileFormat) \
    X(AMediaExtractor_getPsshInfo) X(AMediaExtractor_getSampleCryptoInfo) X(AMediaExtractor_getSampleFlags) \
    X(AMediaExtractor_getSampleFormat) X(AMediaExtractor_getSampleSize) X(AMediaExtractor_getSampleTime) \
    X(AMediaExtractor_getSampleTrackIndex) X(AMediaExtractor_getTrackCount) X(AMediaExtractor_getTrackFormat) \
    X(AMediaExtractor_new) X(AMediaExtractor_readSampleData) X(AMediaExtractor_seekTo) X(AMediaExtractor_selectTrack) \
    X(AMediaExtractor_setDataSource) X(AMediaExtractor_setDataSourceCustom) X(AMediaExtractor_unselectTrack) \
    X(AMediaFormat_clear) X(AMediaFormat_copy) X(AMediaFormat_delete) X(AMediaFormat_getBuffer) \
    X(AMediaFormat_getDouble) X(AMediaFormat_getFloat) X(AMediaFormat_getInt32) X(AMediaFormat_getInt64) \
    X(AMediaFormat_getRect) X(AMediaFormat_getSize) X(AMediaFormat_getString) X(AMediaFormat_new) \
    X(AMediaFormat_setBuffer) X(AMediaFormat_setDouble) X(AMediaFormat_setFloat) X(AMediaFormat_setInt32) \
    X(AMediaFormat_setInt64) X(AMediaFormat_setRect) X(AMediaFormat_setSize) X(AMediaFormat_setString) \
    X(AMediaFormat_toString)
#define MEDIA_NO_DRM(X) \
    X(AMediaDrm_closeSession) X(AMediaDrm_decrypt) X(AMediaDrm_encrypt) X(AMediaDrm_getKeyRequest) \
    X(AMediaDrm_getKeyRequestWithDefaultUrlAndType) X(AMediaDrm_getPropertyByteArray) X(AMediaDrm_getPropertyString) \
    X(AMediaDrm_getProvisionRequest) X(AMediaDrm_getSecureStops) X(AMediaDrm_openSession) \
    X(AMediaDrm_provideKeyResponse) X(AMediaDrm_provideProvisionResponse) X(AMediaDrm_queryKeyStatus) \
    X(AMediaDrm_releaseSecureStops) X(AMediaDrm_removeKeys) X(AMediaDrm_restoreKeys) X(AMediaDrm_setOnEventListener) \
    X(AMediaDrm_setPropertyByteArray) X(AMediaDrm_setPropertyString) X(AMediaDrm_setOnExpirationUpdateListener) \
    X(AMediaDrm_setOnKeysChangeListener) X(AMediaDrm_sign) X(AMediaDrm_verify)
#define MEDIA_KEYS(X) \
    X(AMEDIACODEC_KEY_HDR10_PLUS_INFO) X(AMEDIACODEC_KEY_LOW_LATENCY) X(AMEDIACODEC_KEY_OFFSET_TIME) \
    X(AMEDIACODEC_KEY_REQUEST_SYNC_FRAME) X(AMEDIACODEC_KEY_SUSPEND) X(AMEDIACODEC_KEY_SUSPEND_TIME) \
    X(AMEDIACODEC_KEY_VIDEO_BITRATE) X(AMEDIAFORMAT_KEY_AAC_DRC_ATTENUATION_FACTOR) \
    X(AMEDIAFORMAT_KEY_AAC_DRC_BOOST_FACTOR) X(AMEDIAFORMAT_KEY_AAC_DRC_HEAVY_COMPRESSION) \
    X(AMEDIAFORMAT_KEY_AAC_DRC_TARGET_REFERENCE_LEVEL) X(AMEDIAFORMAT_KEY_AAC_ENCODED_TARGET_LEVEL) \
    X(AMEDIAFORMAT_KEY_AAC_MAX_OUTPUT_CHANNEL_COUNT) X(AMEDIAFORMAT_KEY_AAC_PROFILE) X(AMEDIAFORMAT_KEY_AAC_SBR_MODE) \
    X(AMEDIAFORMAT_KEY_ALBUM) X(AMEDIAFORMAT_KEY_ALBUMART) X(AMEDIAFORMAT_KEY_ALBUMARTIST) \
    X(AMEDIAFORMAT_KEY_ALLOW_FRAME_DROP) X(AMEDIAFORMAT_KEY_ARTIST) X(AMEDIAFORMAT_KEY_AUDIO_PRESENTATION_INFO) \
    X(AMEDIAFORMAT_KEY_AUDIO_SESSION_ID) X(AMEDIAFORMAT_KEY_AUTHOR) X(AMEDIAFORMAT_KEY_BITRATE_MODE) \
    X(AMEDIAFORMAT_KEY_BIT_RATE) X(AMEDIAFORMAT_KEY_BITS_PER_SAMPLE) X(AMEDIAFORMAT_KEY_CAPTURE_RATE) \
    X(AMEDIAFORMAT_KEY_CDTRACKNUMBER) X(AMEDIAFORMAT_KEY_CHANNEL_COUNT) X(AMEDIAFORMAT_KEY_CHANNEL_MASK) \
    X(AMEDIAFORMAT_KEY_COLOR_FORMAT) X(AMEDIAFORMAT_KEY_COLOR_RANGE) X(AMEDIAFORMAT_KEY_COLOR_STANDARD) \
    X(AMEDIAFORMAT_KEY_COLOR_TRANSFER) X(AMEDIAFORMAT_KEY_COMPILATION) X(AMEDIAFORMAT_KEY_COMPLEXITY) \
    X(AMEDIAFORMAT_KEY_COMPOSER) X(AMEDIAFORMAT_KEY_CREATE_INPUT_SURFACE_SUSPENDED) \
    X(AMEDIAFORMAT_KEY_CRYPTO_DEFAULT_IV_SIZE) X(AMEDIAFORMAT_KEY_CRYPTO_ENCRYPTED_BYTE_BLOCK) \
    X(AMEDIAFORMAT_KEY_CRYPTO_ENCRYPTED_SIZES) X(AMEDIAFORMAT_KEY_CRYPTO_IV) X(AMEDIAFORMAT_KEY_CRYPTO_KEY) \
    X(AMEDIAFORMAT_KEY_CRYPTO_MODE) X(AMEDIAFORMAT_KEY_CRYPTO_PLAIN_SIZES) X(AMEDIAFORMAT_KEY_CRYPTO_SKIP_BYTE_BLOCK) \
    X(AMEDIAFORMAT_KEY_CSD) X(AMEDIAFORMAT_KEY_CSD_0) X(AMEDIAFORMAT_KEY_CSD_1) X(AMEDIAFORMAT_KEY_CSD_2) \
    X(AMEDIAFORMAT_KEY_CSD_AVC) X(AMEDIAFORMAT_KEY_CSD_HEVC) X(AMEDIAFORMAT_KEY_D263) X(AMEDIAFORMAT_KEY_DATE) \
    X(AMEDIAFORMAT_KEY_DISCNUMBER) X(AMEDIAFORMAT_KEY_DISPLAY_CROP) X(AMEDIAFORMAT_KEY_DISPLAY_HEIGHT) \
    X(AMEDIAFORMAT_KEY_DISPLAY_WIDTH) X(AMEDIAFORMAT_KEY_DURATION) X(AMEDIAFORMAT_KEY_ENCODER_DELAY) \
    X(AMEDIAFORMAT_KEY_ENCODER_PADDING) X(AMEDIAFORMAT_KEY_ESDS) X(AMEDIAFORMAT_KEY_EXIF_OFFSET) \
    X(AMEDIAFORMAT_KEY_EXIF_SIZE) X(AMEDIAFORMAT_KEY_FRAME_COUNT) X(AMEDIAFORMAT_KEY_FLAC_COMPRESSION_LEVEL) \
    X(AMEDIAFORMAT_KEY_FRAME_RATE) X(AMEDIAFORMAT_KEY_GENRE) X(AMEDIAFORMAT_KEY_GRID_COLUMNS) \
    X(AMEDIAFORMAT_KEY_GRID_ROWS) X(AMEDIAFORMAT_KEY_HAPTIC_CHANNEL_COUNT) X(AMEDIAFORMAT_KEY_HDR_STATIC_INFO) \
    X(AMEDIAFORMAT_KEY_HDR10_PLUS_INFO) X(AMEDIAFORMAT_KEY_HEIGHT) X(AMEDIAFORMAT_KEY_ICC_PROFILE) \
    X(AMEDIAFORMAT_KEY_INTRA_REFRESH_PERIOD) X(AMEDIAFORMAT_KEY_IS_ADTS) X(AMEDIAFORMAT_KEY_IS_AUTOSELECT) \
    X(AMEDIAFORMAT_KEY_IS_DEFAULT) X(AMEDIAFORMAT_KEY_IS_FORCED_SUBTITLE) X(AMEDIAFORMAT_KEY_IS_SYNC_FRAME) \
    X(AMEDIAFORMAT_KEY_I_FRAME_INTERVAL) X(AMEDIAFORMAT_KEY_LANGUAGE) X(AMEDIAFORMAT_KEY_LAST_SAMPLE_INDEX_IN_CHUNK) \
    X(AMEDIAFORMAT_KEY_LATENCY) X(AMEDIAFORMAT_KEY_LEVEL) X(AMEDIAFORMAT_KEY_LOCATION) X(AMEDIAFORMAT_KEY_LOOP) \
    X(AMEDIAFORMAT_KEY_LOW_LATENCY) X(AMEDIAFORMAT_KEY_LYRICIST) X(AMEDIAFORMAT_KEY_MANUFACTURER) \
    X(AMEDIAFORMAT_KEY_MAX_B_FRAMES) X(AMEDIAFORMAT_KEY_MAX_BIT_RATE) X(AMEDIAFORMAT_KEY_MAX_FPS_TO_ENCODER) \
    X(AMEDIAFORMAT_KEY_MAX_HEIGHT) X(AMEDIAFORMAT_KEY_MAX_INPUT_SIZE) X(AMEDIAFORMAT_KEY_MAX_PTS_GAP_TO_ENCODER) \
    X(AMEDIAFORMAT_KEY_MAX_WIDTH) X(AMEDIAFORMAT_KEY_MIME) X(AMEDIAFORMAT_KEY_MPEG_USER_DATA) \
    X(AMEDIAFORMAT_KEY_MPEG2_STREAM_HEADER) X(AMEDIAFORMAT_KEY_MPEGH_COMPATIBLE_SETS) \
    X(AMEDIAFORMAT_KEY_MPEGH_PROFILE_LEVEL_INDICATION) X(AMEDIAFORMAT_KEY_MPEGH_REFERENCE_CHANNEL_LAYOUT) \
    X(AMEDIAFORMAT_KEY_OPERATING_RATE) X(AMEDIAFORMAT_KEY_PCM_BIG_ENDIAN) X(AMEDIAFORMAT_KEY_PCM_ENCODING) \
    X(AMEDIAFORMAT_KEY_PRIORITY) X(AMEDIAFORMAT_KEY_PROFILE) X(AMEDIAFORMAT_KEY_PSSH) \
    X(AMEDIAFORMAT_KEY_PUSH_BLANK_BUFFERS_ON_STOP) X(AMEDIAFORMAT_KEY_REPEAT_PREVIOUS_FRAME_AFTER) \
    X(AMEDIAFORMAT_KEY_ROTATION) X(AMEDIAFORMAT_KEY_SAMPLE_FILE_OFFSET) X(AMEDIAFORMAT_KEY_SAMPLE_TIME_BEFORE_APPEND) \
    X(AMEDIAFORMAT_KEY_SAMPLE_RATE) X(AMEDIAFORMAT_KEY_SAR_HEIGHT) X(AMEDIAFORMAT_KEY_SAR_WIDTH) \
    X(AMEDIAFORMAT_KEY_SEI) X(AMEDIAFORMAT_KEY_SLICE_HEIGHT) X(AMEDIAFORMAT_KEY_SLOW_MOTION_MARKERS) \
    X(AMEDIAFORMAT_KEY_STRIDE) X(AMEDIAFORMAT_KEY_TARGET_TIME) X(AMEDIAFORMAT_KEY_TEMPORAL_LAYER_COUNT) \
    X(AMEDIAFORMAT_KEY_TEMPORAL_LAYER_ID) X(AMEDIAFORMAT_KEY_TEMPORAL_LAYERING) X(AMEDIAFORMAT_KEY_TEXT_FORMAT_DATA) \
    X(AMEDIAFORMAT_KEY_THUMBNAIL_CSD_AV1C) X(AMEDIAFORMAT_KEY_THUMBNAIL_CSD_HEVC) \
    X(AMEDIAFORMAT_KEY_THUMBNAIL_HEIGHT) X(AMEDIAFORMAT_KEY_THUMBNAIL_TIME) X(AMEDIAFORMAT_KEY_THUMBNAIL_WIDTH) \
    X(AMEDIAFORMAT_KEY_TITLE) X(AMEDIAFORMAT_KEY_TILE_HEIGHT) X(AMEDIAFORMAT_KEY_TILE_WIDTH) \
    X(AMEDIAFORMAT_KEY_TIME_US) X(AMEDIAFORMAT_KEY_TRACK_INDEX) X(AMEDIAFORMAT_KEY_TRACK_ID) \
    X(AMEDIAFORMAT_KEY_VALID_SAMPLES) X(AMEDIAFORMAT_KEY_WIDTH) X(AMEDIAFORMAT_KEY_XMP_OFFSET) \
    X(AMEDIAFORMAT_KEY_XMP_SIZE) X(AMEDIAFORMAT_KEY_YEAR)

#define FUNCTION(name) {#name, reinterpret_cast<void*>(&SystemV<&::name>::call)},
#define NO_DRM(name) {#name, reinterpret_cast<void*>(&no_drm)},
#define KEY(name) {#name, const_cast<char**>(&::name)},
#define ENTRY(name, function) {#name, reinterpret_cast<void*>(&function)}
const struct { const char* name; void* address; } kEntries[] = {
    MEDIA_FUNCTIONS(FUNCTION)
    ENTRY(AMediaExtractor_setDataSourceFd, extractor_set_fd),
    ENTRY(AMediaDataSource_new, source_new), ENTRY(AMediaDataSource_newUri, SystemV<&::AMediaDataSource_newUri>::call),
    ENTRY(AMediaDataSource_delete, source_delete), ENTRY(AMediaDataSource_setUserdata, source_set_userdata),
    ENTRY(AMediaDataSource_setReadAt, source_set_read), ENTRY(AMediaDataSource_setGetSize, source_set_size),
    ENTRY(AMediaDataSource_setClose, source_set_close), ENTRY(AMediaDataSource_close, SystemV<&::AMediaDataSource_close>::call),
    ENTRY(AMediaDataSource_setGetAvailableSize, source_set_available),
    ENTRY(AMediaCodec_delete, codec_delete), ENTRY(AMediaCodec_configure, codec_configure), ENTRY(AMediaCodec_setOutputSurface, codec_set_output),
    ENTRY(AMediaCodec_queueInputBuffer, codec_queue), ENTRY(AMediaCodec_queueSecureInputBuffer, codec_queue_secure),
    ENTRY(AMediaCodec_setAsyncNotifyCallback, codec_set_callbacks), ENTRY(AMediaCodec_setOnFrameRenderedCallback, codec_set_rendered),
    ENTRY(AMediaCodec_createInputSurface, codec_input_surface), ENTRY(AMediaCodec_createPersistentInputSurface, codec_persistent_surface),
    ENTRY(AMediaCodec_setInputSurface, codec_set_input),
    ENTRY(AMediaMuxer_new, muxer_new), ENTRY(AMediaMuxer_append, muxer_append), ENTRY(AMediaMuxer_delete, muxer_delete),
    ENTRY(AMediaMuxer_setLocation, muxer_location), ENTRY(AMediaMuxer_setOrientationHint, muxer_orientation),
    ENTRY(AMediaMuxer_addTrack, muxer_add_track), ENTRY(AMediaMuxer_start, muxer_start), ENTRY(AMediaMuxer_stop, muxer_stop),
    ENTRY(AMediaMuxer_writeSampleData, muxer_write), ENTRY(AMediaMuxer_getTrackCount, muxer_track_count), ENTRY(AMediaMuxer_getTrackFormat, muxer_track_format),
    ENTRY(AMediaDrm_isCryptoSchemeSupported, no_scheme), ENTRY(AMediaDrm_createByUUID, no_object), ENTRY(AMediaDrm_release, no_release),
    ENTRY(AMediaCrypto_isCryptoSchemeSupported, no_scheme), ENTRY(AMediaCrypto_requiresSecureDecoderComponent, no_scheme),
    ENTRY(AMediaCrypto_new, no_object), ENTRY(AMediaCrypto_delete, no_release),
    MEDIA_NO_DRM(NO_DRM)
    MEDIA_KEYS(KEY)
};
}  // namespace

// The address of a function or a variable of libmediandk.so, or null
// (ndk_image_reader.cpp gives it to the loader).
void* AndroDosNdkMediaSymbol(const char* name) {
    for (const auto& entry : kEntries) {
        if (std::strcmp(entry.name, name) != 0) continue;
        static std::once_flag ready;  // an app may never load media_jni
        std::call_once(ready, [] { if (JavaVM* vm = AndroDosResourceJavaVm()) AndroDosMediaHostReady(vm); });
        return entry.address;
    }
    return nullptr;
}
