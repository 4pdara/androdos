// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The graphics functions of libandroid.so and libjnigraphics.so for apps' ELF
// libraries (art/windows/NDK-HOST.md, "The rest of the NDK's system
// libraries"): AFont*, ASystemFontIterator_*, AFontMatcher_* over minikin's
// system fonts, AImageDecoder* over HWUI's ImageDecoder, and the parts of
// AndroidBitmap_* that ndk_assets.cpp does not have. The work and the error
// codes are those of the originals (frameworks/base native/android/
// system_fonts.cpp, native/graphics/jni/imagedecoder.cpp and bitmap.cpp,
// libs/hwui/apex/android_bitmap.cpp). System V: the app's code calls them.
#include "hardware_buffers.h"
#include "ndk_graphics.h"
#include "GraphicsJNI.h"
#include <MimeType.h>
#include <SkAndroidCodec.h>
#include <SkCodec.h>
#include <SkCodecAnimation.h>
#include <SkColorSpace.h>
#include <SkImageInfo.h>
#include <SkPixelRef.h>
#include <SkStream.h>
#include <android/asset_manager.h>
#include <android/bitmap.h>
#include <android/data_space.h>
#include <android/imagedecoder.h>
#include <android/rect.h>
#include <android_runtime/AndroidRuntime.h>
#include <hwui/Bitmap.h>
#include <hwui/ImageDecoder.h>
#include <minikin/FontCollection.h>
#include <minikin/LocaleList.h>
#include <minikin/SystemFonts.h>
#include <utils/Color.h>
#include <windows.h>

#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {
using android::ImageDecoder;

// ---- Fonts (android/font.h, system_fonts.h, font_matcher.h).

struct NdkFont {
    std::string path;
    std::optional<std::string> locale;
    uint16_t weight = 400;
    bool italic = false;
    uint32_t index = 0;
    std::vector<std::pair<uint32_t, float>> axes;
    bool operator==(const NdkFont& o) const {
        return path == o.path && locale == o.locale && weight == o.weight && italic == o.italic && index == o.index && axes == o.axes;
    }
};
struct FontIterator { std::vector<NdkFont> fonts; size_t next = 0; };
struct FontMatcher { minikin::FontStyle style; uint32_t locales = 0; uint32_t variant = 0; };

NdkFont describe(const minikin::Font& font) {
    NdkFont out;
    const auto& typeface = font.baseTypeface();
    out.path = typeface->GetFontPath();
    out.weight = font.style().weight();
    out.italic = font.style().slant() == minikin::FontStyle::Slant::ITALIC;
    out.index = static_cast<uint32_t>(typeface->GetFontIndex());
    for (const auto& axis : typeface->GetAxes()) out.axes.emplace_back(axis.axisTag, axis.value);
    return out;
}
// The font set is made of what Typeface.loadNativeSystemFonts gives: the zygote
// calls it on a device; here the first app that asks does.
void load_native_fonts() {
    JavaVM* vm = AndroDosResourceJavaVm();
    JNIEnv* env = android::AndroidRuntime::getJNIEnv();
    const bool attach = vm && !env;
    if (attach && vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return;
    if (!env) return;
    if (!attach) env->PushLocalFrame(4);
    jclass typeface = env->FindClass("android/graphics/Typeface");
    jmethodID load = typeface ? env->GetStaticMethodID(typeface, "loadNativeSystemFonts", "()V") : nullptr;
    if (load) env->CallStaticVoidMethod(typeface, load);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (attach) vm->DetachCurrentThread(); else env->PopLocalFrame(nullptr);
}
SYSV FontIterator* fonts_open() {
    static std::once_flag loaded;
    std::call_once(loaded, load_native_fonts);
    auto* iterator = new FontIterator;
    minikin::SystemFonts::getFontSet([iterator](const std::vector<std::shared_ptr<minikin::Font>>& set) {
        for (const auto& font : set) {
            NdkFont one = describe(*font);
            if (const uint32_t id = font->getLocaleListId(); id != minikin::kEmptyLocaleListId) one.locale = minikin::getLocaleString(id);
            bool known = false;
            for (const auto& other : iterator->fonts) if (other == one) { known = true; break; }
            if (!known) iterator->fonts.push_back(std::move(one));
        }
    });
    return iterator;
}
SYSV void fonts_close(FontIterator* iterator) { delete iterator; }
SYSV NdkFont* fonts_next(FontIterator* iterator) {
    return iterator && iterator->next < iterator->fonts.size() ? new NdkFont(iterator->fonts[iterator->next++]) : nullptr;
}
SYSV FontMatcher* matcher_create() { return new FontMatcher; }
SYSV void matcher_destroy(FontMatcher* matcher) { delete matcher; }
SYSV void matcher_set_style(FontMatcher* matcher, uint16_t weight, bool italic) {
    matcher->style = minikin::FontStyle(weight, static_cast<minikin::FontStyle::Slant>(italic));
}
SYSV void matcher_set_locales(FontMatcher* matcher, const char* tags) { matcher->locales = minikin::registerLocaleList(tags); }
SYSV void matcher_set_variant(FontMatcher* matcher, uint32_t variant) { matcher->variant = variant; }
SYSV NdkFont* matcher_match(const FontMatcher* matcher, const char* family, const uint16_t* text, uint32_t length, uint32_t* run_length) {
    const auto collection = minikin::SystemFonts::findFontCollection(family);
    const minikin::U16StringPiece piece(text, length);
    const auto runs = collection->itemize(piece, matcher->style, matcher->locales, static_cast<minikin::FamilyVariant>(matcher->variant), 1);
    if (runs.empty()) return nullptr;  // no text
    auto* font = new NdkFont(describe(*collection->getBestFont(piece, runs[0], matcher->style).font));
    if (run_length) *run_length = static_cast<uint32_t>(runs[0].end);
    return font;
}
SYSV void font_close(NdkFont* font) { delete font; }
SYSV const char* font_path(const NdkFont* font) { return font->path.c_str(); }
SYSV uint16_t font_weight(const NdkFont* font) { return font->weight; }
SYSV bool font_italic(const NdkFont* font) { return font->italic; }
SYSV const char* font_locale(const NdkFont* font) { return font->locale ? font->locale->c_str() : nullptr; }
SYSV size_t font_index(const NdkFont* font) { return font->index; }
SYSV size_t font_axes(const NdkFont* font) { return font->axes.size(); }
SYSV uint32_t font_axis_tag(const NdkFont* font, uint32_t axis) { return font->axes.at(axis).first; }
SYSV float font_axis_value(const NdkFont* font, uint32_t axis) { return font->axes.at(axis).second; }

// ---- AImageDecoder.

int error_of(SkCodec::Result result) {
    switch (result) {
        case SkCodec::kSuccess: return ANDROID_IMAGE_DECODER_SUCCESS;
        case SkCodec::kIncompleteInput: return ANDROID_IMAGE_DECODER_INCOMPLETE;
        case SkCodec::kErrorInInput: return ANDROID_IMAGE_DECODER_ERROR;
        case SkCodec::kInvalidInput: return ANDROID_IMAGE_DECODER_INVALID_INPUT;
        case SkCodec::kCouldNotRewind: return ANDROID_IMAGE_DECODER_SEEK_ERROR;
        case SkCodec::kUnimplemented: return ANDROID_IMAGE_DECODER_UNSUPPORTED_FORMAT;
        case SkCodec::kInvalidConversion: return ANDROID_IMAGE_DECODER_INVALID_CONVERSION;
        case SkCodec::kInvalidParameters: return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
        case SkCodec::kInvalidScale: return ANDROID_IMAGE_DECODER_INVALID_SCALE;
        case SkCodec::kInternalError: return ANDROID_IMAGE_DECODER_INTERNAL_ERROR;
        default: return ANDROID_IMAGE_DECODER_INTERNAL_ERROR;
    }
}
SYSV const char* decoder_result_string(int result) {
    static constexpr const char* kNames[] = {"SUCCESS", "INCOMPLETE", "ERROR", "INVALID_CONVERSION", "INVALID_SCALE", "BAD_PARAMETER",
        "INVALID_INPUT", "SEEK_ERROR", "INTERNAL_ERROR", "UNSUPPORTED_FORMAT", "FINISHED", "INVALID_STATE"};
    static const std::vector<std::string> names = [] {
        std::vector<std::string> all;
        for (const char* name : kNames) all.push_back(std::string("ANDROID_IMAGE_DECODER_") + name);
        return all;
    }();
    const int index = -result;
    return index >= 0 && index < static_cast<int>(names.size()) ? names[index].c_str() : nullptr;
}
// The app's asset, as native/graphics/jni/aassetstreamadaptor.cpp.
class AssetStream final : public SkStreamRewindable {
public:
    explicit AssetStream(AAsset* asset) : asset_(asset) {}
    bool rewind() override { return AAsset_seek64(asset_, 0, SEEK_SET) != -1; }
    size_t read(void* buffer, size_t size) override {
        if (!size) return 0;
        if (!buffer) {
            const off64_t from = AAsset_seek64(asset_, 0, SEEK_CUR), length = AAsset_getLength64(asset_);
            if (from < 0) return 0;
            const off64_t to = AAsset_seek64(asset_, std::min<off64_t>(static_cast<off64_t>(size), length - from), SEEK_CUR);
            return to < 0 ? 0 : static_cast<size_t>(to - from);
        }
        const int got = AAsset_read(asset_, buffer, size);
        return got > 0 ? static_cast<size_t>(got) : 0;
    }
    bool hasLength() const override { return true; }
    size_t getLength() const override { return static_cast<size_t>(AAsset_getLength64(asset_)); }
    bool isAtEnd() const override { return AAsset_getRemainingLength64(asset_) == 0; }
    SkStreamRewindable* onDuplicate() const override { return nullptr; }
private:
    AAsset* asset_;
};
// A descriptor of the app's native code: Linux system calls on its table.
enum { kRead = 0, kClose = 3, kSeek = 8, kControl = 72, kDuplicate = 1030 /* F_DUPFD_CLOEXEC */ };
class DescriptorStream final : public SkStreamRewindable {
public:
    static std::unique_ptr<DescriptorStream> make(int fd) {
        const auto call = AndroDosAppSystemCall();
        if (!call || call(kSeek, fd, 0, SEEK_CUR, 0) < 0) return nullptr;
        const int64_t mine = call(kControl, fd, kDuplicate, 0, 0);
        return mine < 0 ? nullptr : std::unique_ptr<DescriptorStream>(new DescriptorStream(static_cast<int>(mine)));
    }
    ~DescriptorStream() override { call_(kClose, fd_, 0, 0, 0); }
    // SkFILEStream's: from where the descriptor stood.
    bool rewind() override { end_ = false; return call_(kSeek, fd_, start_, SEEK_SET, 0) >= 0; }
    size_t read(void* buffer, size_t size) override {
        if (!buffer) {
            const int64_t from = position(), to = std::min<int64_t>(from + static_cast<int64_t>(size), length_);
            return from >= 0 && call_(kSeek, fd_, to, SEEK_SET, 0) >= 0 ? static_cast<size_t>(to - from) : 0;
        }
        size_t done = 0;
        while (done < size) {
            const int64_t got = call_(kRead, fd_, reinterpret_cast<int64_t>(buffer) + static_cast<int64_t>(done), static_cast<int64_t>(size - done), 0);
            if (got <= 0) { end_ = true; break; }
            done += static_cast<size_t>(got);
        }
        return done;
    }
    bool isAtEnd() const override { return end_ || position() >= length_; }
    bool hasLength() const override { return true; }
    size_t getLength() const override { return static_cast<size_t>(length_ - start_); }
private:
    explicit DescriptorStream(int fd) : call_(AndroDosAppSystemCall()), fd_(fd), start_(position()), length_(call_(kSeek, fd, 0, SEEK_END, 0)) {
        call_(kSeek, fd, start_, SEEK_SET, 0);
    }
    SkStreamRewindable* onDuplicate() const override { return nullptr; }
    int64_t position() const { return call_(kSeek, fd_, 0, SEEK_CUR, 0); }
    AndroDosAppSystemCallFunction call_;
    int fd_;
    int64_t start_, length_;
    bool end_ = false;
};
int decoder_from(std::unique_ptr<SkStreamRewindable> stream, ImageDecoder** out) {
    SkCodec::Result result = SkCodec::kInternalError;
    auto codec = SkCodec::MakeFromStream(std::move(stream), &result, nullptr, SkCodec::SelectionPolicy::kPreferAnimation);
    auto android_codec = codec ? SkAndroidCodec::MakeFromCodec(std::move(codec)) : nullptr;
    if (!android_codec) return error_of(result == SkCodec::kSuccess ? SkCodec::kUnimplemented : result);
    *out = new ImageDecoder(std::move(android_codec));
    return ANDROID_IMAGE_DECODER_SUCCESS;
}
SYSV int decoder_from_asset(AAsset* asset, ImageDecoder** out) {
    if (!asset || !out) return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
    *out = nullptr;
    return decoder_from(std::make_unique<AssetStream>(asset), out);
}
SYSV int decoder_from_fd(int fd, ImageDecoder** out) {
    if (fd <= 0 || !out) return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
    auto stream = DescriptorStream::make(fd);
    return stream ? decoder_from(std::move(stream), out) : ANDROID_IMAGE_DECODER_BAD_PARAMETER;
}
SYSV int decoder_from_buffer(const void* buffer, size_t length, ImageDecoder** out) {
    if (!buffer || !length || !out) return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
    *out = nullptr;
    return decoder_from(std::make_unique<SkMemoryStream>(buffer, length, false), out);  // the app keeps the bytes
}
SYSV void decoder_delete(ImageDecoder* decoder) { delete decoder; }

SkColorType color_type(int32_t format, SkColorType alpha8) {
    switch (format) {
        case ANDROID_BITMAP_FORMAT_RGBA_8888: return kN32_SkColorType;
        case ANDROID_BITMAP_FORMAT_RGB_565: return kRGB_565_SkColorType;
        case ANDROID_BITMAP_FORMAT_RGBA_4444: return kARGB_4444_SkColorType;
        case ANDROID_BITMAP_FORMAT_A_8: return alpha8;
        case ANDROID_BITMAP_FORMAT_RGBA_F16: return kRGBA_F16_SkColorType;
        case ANDROID_BITMAP_FORMAT_RGBA_1010102: return kRGBA_1010102_SkColorType;
        default: return kUnknown_SkColorType;
    }
}
// What the setters share: no decoder, or one past its first frame.
int not_settable(const ImageDecoder* decoder) {
    return !decoder ? ANDROID_IMAGE_DECODER_BAD_PARAMETER : decoder->currentFrame() != 0 ? ANDROID_IMAGE_DECODER_INVALID_STATE : 0;
}
SYSV int decoder_set_format(ImageDecoder* decoder, int32_t format) {
    if (format < ANDROID_BITMAP_FORMAT_NONE || format > ANDROID_BITMAP_FORMAT_RGBA_1010102) return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
    if (const int error = not_settable(decoder)) return error;
    // A_8: SkCodec decodes one channel as gray, which Android takes as alpha.
    return decoder->setOutColorType(color_type(format, kGray_8_SkColorType)) ? ANDROID_IMAGE_DECODER_SUCCESS : ANDROID_IMAGE_DECODER_INVALID_CONVERSION;
}
SYSV int decoder_set_data_space(ImageDecoder* decoder, int32_t dataspace) {
    auto space = android::uirenderer::DataSpaceToColorSpace(static_cast<android_dataspace>(dataspace));
    if (!decoder || !dataspace || !space) return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
    if (const int error = not_settable(decoder)) return error;
    decoder->setOutColorSpace(std::move(space));
    return ANDROID_IMAGE_DECODER_SUCCESS;
}
SYSV int decoder_set_unpremultiplied(ImageDecoder* decoder, bool required) {
    if (const int error = not_settable(decoder)) return error;
    return decoder->setUnpremultipliedRequired(required) ? ANDROID_IMAGE_DECODER_SUCCESS : ANDROID_IMAGE_DECODER_INVALID_CONVERSION;
}
SYSV int decoder_set_target(ImageDecoder* decoder, int32_t width, int32_t height) {
    if (const int error = not_settable(decoder)) return error;
    return decoder->setTargetSize(width, height) ? ANDROID_IMAGE_DECODER_SUCCESS : ANDROID_IMAGE_DECODER_INVALID_SCALE;
}
SYSV int decoder_set_crop(ImageDecoder* decoder, ARect crop) {
    if (const int error = not_settable(decoder)) return error;
    SkIRect rect;
    rect.setLTRB(crop.left, crop.top, crop.right, crop.bottom);
    return decoder->setCropRect(rect == SkIRect::MakeEmpty() ? nullptr : &rect) ? ANDROID_IMAGE_DECODER_SUCCESS : ANDROID_IMAGE_DECODER_BAD_PARAMETER;
}
SYSV int decoder_sampled_size(const ImageDecoder* decoder, int sample, int32_t* width, int32_t* height) {
    if (!decoder || !width || !height || sample < 1) return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
    const SkISize size = decoder->getSampledDimensions(sample);
    *width = size.width();
    *height = size.height();
    return ANDROID_IMAGE_DECODER_SUCCESS;
}
SYSV size_t decoder_minimum_stride(ImageDecoder* decoder) { return decoder ? decoder->getOutputInfo().minRowBytes() : 0; }
SYSV int decoder_decode(ImageDecoder* decoder, void* pixels, size_t stride, size_t size) {
    if (!decoder || !pixels || !stride) return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
    const SkImageInfo info = decoder->getOutputInfo();
    const size_t least = info.computeByteSize(stride);
    if (SkImageInfo::ByteSizeOverflowed(least) || size < least || !info.validRowBytes(stride)) return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
    return decoder->finished() ? ANDROID_IMAGE_DECODER_FINISHED : error_of(decoder->decode(pixels, stride));
}
SYSV bool decoder_animated(ImageDecoder* decoder) { return decoder && decoder->isAnimated(); }
SYSV int32_t decoder_repeats(ImageDecoder* decoder) {
    if (!decoder) return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
    const int count = decoder->mCodec->codec()->getRepetitionCount();
    return count < 0 ? static_cast<int32_t>(ANDROID_IMAGE_DECODER_INFINITE) : count;  // kRepetitionCountInfinite is -1
}
SYSV int decoder_advance(ImageDecoder* decoder) {
    if (!decoder || !decoder->isAnimated()) return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
    const auto type = decoder->getOutputInfo().colorType();
    if (type != kN32_SkColorType && type != kRGBA_F16_SkColorType) return ANDROID_IMAGE_DECODER_INVALID_STATE;
    if (decoder->advanceFrame()) return ANDROID_IMAGE_DECODER_SUCCESS;
    return decoder->finished() ? ANDROID_IMAGE_DECODER_FINISHED : ANDROID_IMAGE_DECODER_INCOMPLETE;
}
SYSV int decoder_rewind(ImageDecoder* decoder) {
    if (!decoder || !decoder->isAnimated()) return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
    return decoder->rewind() ? ANDROID_IMAGE_DECODER_SUCCESS : ANDROID_IMAGE_DECODER_SEEK_ERROR;
}
SYSV void decoder_handle_previous(ImageDecoder* decoder, bool handle) { if (decoder) decoder->setHandleRestorePrevious(handle); }

// The header info is the decoder itself.
SYSV const ImageDecoder* decoder_header(const ImageDecoder* decoder) { return decoder; }
SYSV int32_t header_width(const ImageDecoder* info) { return info ? info->width() : 0; }
SYSV int32_t header_height(const ImageDecoder* info) { return info ? info->height() : 0; }
SYSV const char* header_mime(const ImageDecoder* info) { return info ? getMimeType(info->mCodec->getEncodedFormat()) : nullptr; }
SYSV int32_t header_data_space(const ImageDecoder* info) {
    if (!info) return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
    const SkColorType type = info->mCodec->computeOutputColorType(kN32_SkColorType);
    return android::uirenderer::ColorSpaceToADataSpace(info->getDefaultColorSpace().get(), type);
}
SYSV int32_t header_format(const ImageDecoder* info) {
    if (!info) return ANDROID_BITMAP_FORMAT_NONE;
    switch (info->mCodec->computeOutputColorType(kN32_SkColorType)) {
        case kN32_SkColorType: return ANDROID_BITMAP_FORMAT_RGBA_8888;
        case kRGB_565_SkColorType: return ANDROID_BITMAP_FORMAT_RGB_565;
        case kARGB_4444_SkColorType: return ANDROID_BITMAP_FORMAT_RGBA_4444;
        case kAlpha_8_SkColorType: return ANDROID_BITMAP_FORMAT_A_8;
        case kRGBA_F16_SkColorType: return ANDROID_BITMAP_FORMAT_RGBA_F16;
        case kRGBA_1010102_SkColorType: return ANDROID_BITMAP_FORMAT_RGBA_1010102;
        default: return ANDROID_BITMAP_FORMAT_NONE;
    }
}
SYSV int header_alpha(const ImageDecoder* info) {
    if (!info) return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
    return info->mCodec->getInfo().alphaType() == kOpaque_SkAlphaType ? ANDROID_BITMAP_FLAGS_ALPHA_OPAQUE : ANDROID_BITMAP_FLAGS_ALPHA_PREMUL;
}
SYSV SkCodec::FrameInfo* frame_create() { return new SkCodec::FrameInfo(); }
SYSV void frame_delete(SkCodec::FrameInfo* info) { delete info; }
SYSV int decoder_frame(ImageDecoder* decoder, SkCodec::FrameInfo* info) {
    if (!decoder || !info) return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
    if (decoder->finished()) return ANDROID_IMAGE_DECODER_FINISHED;
    *info = decoder->getCurrentFrameInfo();
    return ANDROID_IMAGE_DECODER_SUCCESS;
}
SYSV int64_t frame_duration(const SkCodec::FrameInfo* info) { return info ? info->fDuration * int64_t{1000000} : ANDROID_IMAGE_DECODER_BAD_PARAMETER; }
SYSV ARect frame_rect(const SkCodec::FrameInfo* info) {
    if (!info) return {0, 0, 0, 0};
    const SkIRect& r = info->fFrameRect;
    return {r.left(), r.top(), r.right(), r.bottom()};
}
SYSV bool frame_alpha(const SkCodec::FrameInfo* info) { return info && info->fHasAlphaWithinBounds; }
static_assert(static_cast<int>(SkCodecAnimation::DisposalMethod::kKeep) == ANDROID_IMAGE_DECODER_DISPOSE_OP_NONE &&
              static_cast<int>(SkCodecAnimation::DisposalMethod::kRestoreBGColor) == ANDROID_IMAGE_DECODER_DISPOSE_OP_BACKGROUND &&
              static_cast<int>(SkCodecAnimation::DisposalMethod::kRestorePrevious) == ANDROID_IMAGE_DECODER_DISPOSE_OP_PREVIOUS);
SYSV int32_t frame_dispose(const SkCodec::FrameInfo* info) {
    return info ? static_cast<int32_t>(info->fDisposalMethod) : static_cast<int32_t>(ANDROID_IMAGE_DECODER_BAD_PARAMETER);
}
SYSV int32_t frame_blend(const SkCodec::FrameInfo* info) {
    if (!info) return ANDROID_IMAGE_DECODER_BAD_PARAMETER;
    return info->fBlend == SkCodecAnimation::Blend::kSrc ? ANDROID_IMAGE_DECODER_BLEND_OP_SRC : ANDROID_IMAGE_DECODER_BLEND_OP_SRC_OVER;
}

// ---- AndroidBitmap. The app's JNIEnv is the loader's: this thread's own is used.

android::Bitmap* bitmap_of(jobject object) {
    JNIEnv* env = android::AndroidRuntime::getJNIEnv();
    return env ? GraphicsJNI::getNativeBitmap(env, object) : nullptr;
}
SYSV int32_t bitmap_data_space(JNIEnv* env, jobject object) {
    android::Bitmap* bitmap = env && object ? bitmap_of(object) : nullptr;
    if (!bitmap) return ADATASPACE_UNKNOWN;
    const SkImageInfo info = bitmap->info();
    return android::uirenderer::ColorSpaceToADataSpace(info.colorSpace(), info.colorType());
}
// The buffer of a bitmap made of one, or asked for as Config.HARDWARE
// (buffer_bitmap.cpp), with a reference for the app.
SYSV int bitmap_hardware_buffer(JNIEnv* env, jobject object, void** out) {
    if (!env || !object || !out) return ANDROID_BITMAP_RESULT_BAD_PARAMETER;
    *out = nullptr;
    android::Bitmap* bitmap = bitmap_of(object);
    if (!bitmap) return ANDROID_BITMAP_RESULT_JNI_EXCEPTION;
    *out = AndroDosBufferOfBitmap(*bitmap);
    return *out ? ANDROID_BITMAP_RESULT_SUCCESS : ANDROID_BITMAP_RESULT_BAD_PARAMETER;
}
using WriteFunction = bool (SYSV*)(void* context, const void* data, size_t size);
class AppWriter final : public SkWStream {
public:
    AppWriter(void* context, WriteFunction write) : context_(context), write_(write) {}
    bool write(const void* data, size_t size) override {
        if (!write_(context_, data, size)) return false;
        written_ += size;
        return true;
    }
    size_t bytesWritten() const override { return written_; }
private:
    void* context_;
    WriteFunction write_;
    size_t written_ = 0;
};
SYSV int bitmap_compress(const AndroidBitmapInfo* info, int32_t dataspace, const void* pixels, int32_t format, int32_t quality, void* context, WriteFunction write) {
    if (!info || !pixels || !write || quality < 0 || quality > 100) return ANDROID_BITMAP_RESULT_BAD_PARAMETER;
    android::Bitmap::JavaCompressFormat to;
    switch (format) {
        case ANDROID_BITMAP_COMPRESS_FORMAT_JPEG: to = android::Bitmap::JavaCompressFormat::Jpeg; break;
        case ANDROID_BITMAP_COMPRESS_FORMAT_PNG: to = android::Bitmap::JavaCompressFormat::Png; break;
        case ANDROID_BITMAP_COMPRESS_FORMAT_WEBP_LOSSY: to = android::Bitmap::JavaCompressFormat::WebpLossy; break;
        case ANDROID_BITMAP_COMPRESS_FORMAT_WEBP_LOSSLESS: to = android::Bitmap::JavaCompressFormat::WebpLossless; break;
        default: return ANDROID_BITMAP_RESULT_BAD_PARAMETER;
    }
    const SkColorType type = info->format == ANDROID_BITMAP_FORMAT_RGBA_4444 ? kUnknown_SkColorType : color_type(info->format, kAlpha_8_SkColorType);
    const uint32_t alpha = info->flags & ANDROID_BITMAP_FLAGS_ALPHA_MASK;
    if (type == kUnknown_SkColorType || alpha > ANDROID_BITMAP_FLAGS_ALPHA_UNPREMUL) return ANDROID_BITMAP_RESULT_BAD_PARAMETER;
    const SkAlphaType alpha_type = alpha == ANDROID_BITMAP_FLAGS_ALPHA_OPAQUE ? kOpaque_SkAlphaType
        : alpha == ANDROID_BITMAP_FLAGS_ALPHA_UNPREMUL ? kUnpremul_SkAlphaType : kPremul_SkAlphaType;
    sk_sp<SkColorSpace> space;
    if (type != kAlpha_8_SkColorType) {
        space = android::uirenderer::DataSpaceToColorSpace(static_cast<android_dataspace>(dataspace));
        if (!space || dataspace == ADATASPACE_UNKNOWN) return ANDROID_BITMAP_RESULT_BAD_PARAMETER;
    }
    size_t size = 0;
    if (!android::Bitmap::computeAllocationSize(info->stride, static_cast<int>(info->height), &size)) return ANDROID_BITMAP_RESULT_BAD_PARAMETER;
    const auto image = SkImageInfo::Make(static_cast<int>(info->width), static_cast<int>(info->height), type, alpha_type, std::move(space));
    SkBitmap check;
    if (!check.installPixels(image, const_cast<void*>(pixels), info->stride)) return ANDROID_BITMAP_RESULT_BAD_PARAMETER;
    SkPixelRef reference(static_cast<int>(info->width), static_cast<int>(info->height), const_cast<void*>(pixels), info->stride);
    AppWriter stream(context, write);
    return android::Bitmap::createFrom(image, reference)->compress(to, quality, &stream) ? ANDROID_BITMAP_RESULT_SUCCESS : ANDROID_BITMAP_RESULT_JNI_EXCEPTION;
}

#define ENTRY(name, function) {name, reinterpret_cast<void*>(&function)}
const struct { const char* name; void* address; } kEntries[] = {
    ENTRY("ASystemFontIterator_open", fonts_open), ENTRY("ASystemFontIterator_close", fonts_close), ENTRY("ASystemFontIterator_next", fonts_next),
    ENTRY("AFontMatcher_create", matcher_create), ENTRY("AFontMatcher_destroy", matcher_destroy), ENTRY("AFontMatcher_setStyle", matcher_set_style),
    ENTRY("AFontMatcher_setLocales", matcher_set_locales), ENTRY("AFontMatcher_setFamilyVariant", matcher_set_variant), ENTRY("AFontMatcher_match", matcher_match),
    ENTRY("AFont_close", font_close), ENTRY("AFont_getFontFilePath", font_path), ENTRY("AFont_getWeight", font_weight), ENTRY("AFont_isItalic", font_italic),
    ENTRY("AFont_getLocale", font_locale), ENTRY("AFont_getCollectionIndex", font_index), ENTRY("AFont_getAxisCount", font_axes),
    ENTRY("AFont_getAxisTag", font_axis_tag), ENTRY("AFont_getAxisValue", font_axis_value),
    ENTRY("AImageDecoder_resultToString", decoder_result_string), ENTRY("AImageDecoder_createFromAAsset", decoder_from_asset),
    ENTRY("AImageDecoder_createFromFd", decoder_from_fd), ENTRY("AImageDecoder_createFromBuffer", decoder_from_buffer), ENTRY("AImageDecoder_delete", decoder_delete),
    ENTRY("AImageDecoder_setAndroidBitmapFormat", decoder_set_format), ENTRY("AImageDecoder_setUnpremultipliedRequired", decoder_set_unpremultiplied),
    ENTRY("AImageDecoder_setDataSpace", decoder_set_data_space), ENTRY("AImageDecoder_getHeaderInfo", decoder_header),
    ENTRY("AImageDecoder_getMinimumStride", decoder_minimum_stride), ENTRY("AImageDecoder_decodeImage", decoder_decode),
    ENTRY("AImageDecoder_setTargetSize", decoder_set_target), ENTRY("AImageDecoder_computeSampledSize", decoder_sampled_size),
    ENTRY("AImageDecoder_setCrop", decoder_set_crop), ENTRY("AImageDecoder_isAnimated", decoder_animated), ENTRY("AImageDecoder_getRepeatCount", decoder_repeats),
    ENTRY("AImageDecoder_advanceFrame", decoder_advance), ENTRY("AImageDecoder_rewind", decoder_rewind), ENTRY("AImageDecoder_getFrameInfo", decoder_frame),
    ENTRY("AImageDecoder_setInternallyHandleDisposePrevious", decoder_handle_previous),
    ENTRY("AImageDecoderHeaderInfo_getWidth", header_width), ENTRY("AImageDecoderHeaderInfo_getHeight", header_height),
    ENTRY("AImageDecoderHeaderInfo_getMimeType", header_mime), ENTRY("AImageDecoderHeaderInfo_getAlphaFlags", header_alpha),
    ENTRY("AImageDecoderHeaderInfo_getAndroidBitmapFormat", header_format), ENTRY("AImageDecoderHeaderInfo_getDataSpace", header_data_space),
    ENTRY("AImageDecoderFrameInfo_create", frame_create), ENTRY("AImageDecoderFrameInfo_delete", frame_delete),
    ENTRY("AImageDecoderFrameInfo_getDuration", frame_duration), ENTRY("AImageDecoderFrameInfo_getFrameRect", frame_rect),
    ENTRY("AImageDecoderFrameInfo_hasAlphaWithinBounds", frame_alpha), ENTRY("AImageDecoderFrameInfo_getDisposeOp", frame_dispose),
    ENTRY("AImageDecoderFrameInfo_getBlendOp", frame_blend),
    ENTRY("AndroidBitmap_getDataSpace", bitmap_data_space), ENTRY("AndroidBitmap_getHardwareBuffer", bitmap_hardware_buffer),
    ENTRY("AndroidBitmap_compress", bitmap_compress),
};
}  // namespace

AndroDosAppSystemCallFunction AndroDosAppSystemCall() {
    static const auto function = [] {
        HMODULE vm = GetModuleHandleW(L"AndroDosArtVm.dll");
        return vm ? reinterpret_cast<AndroDosAppSystemCallFunction>(reinterpret_cast<void*>(GetProcAddress(vm, "AndroDosArtVmAppSystemCall"))) : nullptr;
    }();
    return function;
}
extern "C" __declspec(dllexport) void* AndroDosNdkGraphicsSymbol(const char* name) {
    if (!name) return nullptr;
    for (const auto& entry : kEntries) if (std::strcmp(entry.name, name) == 0) return entry.address;
#if defined(ANDRODOS_APP_GL)
    return AndroDosNdkSurfaceSymbol(name);
#else
    return nullptr;
#endif
}
