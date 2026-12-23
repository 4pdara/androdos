// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// MediaCodecList::getInstance() for this host (art/framework/MEDIA-HOST.md).
// On Android the list is built in the media.player service (or locally) by
// Codec2InfoBuilder from the Codec2 HAL service's components and the
// media_codecs*.xml files of the swcodec APEX and the vendor partition. Here
// the components are the platform component store's in this process, so the
// list is built from them directly, with the original MediaCodecListWriter
// and MediaCodecInfo: exactly the components that are linked and can be made,
// each with its aliases, rank, the software-only attribute, and the limits a
// media_codecs.xml <Limit> would give (sample-rate-ranges, max-channel-count,
// bitrate-range), taken from the component's own supported values, and its
// profile/levels (Codec2Mapper, as Codec2InfoBuilder maps them); for video
// decoders (milestone 3) see DescribeVideo. The encoders are the host's
// (encoder/host_encoder.h): AAC, and H.264 when this Windows has an encoder.
#include <media/stagefright/MediaCodecList.h>
#include "encoder/host_encoder.h"
#include <cstdio>

#include <C2Component.h>
#include <C2Config.h>
#include <C2PlatformSupport.h>
#include <Codec2Mapper.h>
#include <media/MediaCodecInfo.h>
#include <media/stagefright/MediaCodecListWriter.h>
#include <media/stagefright/foundation/AMessage.h>
#include <media/stagefright/foundation/AString.h>
#include <media/stagefright/MediaCodecConstants.h>
#include <utils/Log.h>
#include <system/graphics.h>

#include <algorithm>
#include <mutex>
#include <string>

extern "C" void AndroDosMediaHostInit();

namespace android {

namespace {

class HostCodecList : public BnMediaCodecList {
public:
    HostCodecList(std::vector<sp<MediaCodecInfo>> infos, sp<AMessage> settings)
        : mInfos(std::move(infos)), mSettings(std::move(settings)) {}
    size_t countCodecs() const override { return mInfos.size(); }
    sp<MediaCodecInfo> getCodecInfo(size_t index) const override { return index < mInfos.size() ? mInfos[index] : nullptr; }
    const sp<AMessage> getGlobalSettings() const override { return mSettings; }
    ssize_t findCodecByName(const char* name) const override {
        for (size_t i = 0; i < mInfos.size(); ++i) {
            if (!strcmp(mInfos[i]->getCodecName(), name)) return static_cast<ssize_t>(i);
            Vector<AString> aliases;
            mInfos[i]->getAliases(&aliases);
            for (const AString& alias : aliases) if (alias == name) return static_cast<ssize_t>(i);
        }
        return NAME_NOT_FOUND;
    }
    ssize_t findCodecByType(const char* type, bool encoder, size_t startIndex) const override {
        for (size_t i = startIndex; i < mInfos.size(); ++i) {
            if (mInfos[i]->isEncoder() != encoder) continue;
            if (mInfos[i]->getCapabilitiesFor(type) != nullptr) return static_cast<ssize_t>(i);
        }
        return NAME_NOT_FOUND;
    }
private:
    std::vector<sp<MediaCodecInfo>> mInfos;
    sp<AMessage> mSettings;
};

std::string Join(const std::vector<uint32_t>& values) {
    std::string out;
    for (uint32_t value : values) out += (out.empty() ? "" : ",") + std::to_string(value);
    return out;
}

// The supported values of one field of a parameter, as the component reports them.
bool Supported(const std::shared_ptr<C2ComponentInterface>& intf, const C2ParamField& field, C2FieldSupportedValues* values) {
    std::vector<C2FieldSupportedValuesQuery> query = {C2FieldSupportedValuesQuery::Possible(field)};
    if (intf->querySupportedValues_vb(query, C2_MAY_BLOCK) != C2_OK || query[0].status != C2_OK) return false;
    *values = query[0].values;
    return true;
}

// A supported value as the SDK reads it: Java int ranges (Utils.parseIntRange)
// and native int32 ones; a C2 bound past INT32_MAX (UINT32_MAX: no limit)
// is INT32_MAX, as Integer.MAX_VALUE bounds the SDK's ranges.
std::string Int(uint32_t value) {
    return std::to_string(std::min<uint32_t>(value, static_cast<uint32_t>(INT32_MAX)));
}

void DescribeAudio(const std::shared_ptr<C2ComponentInterface>& intf, MediaCodecInfo::CapabilitiesWriter* caps, bool encoder) {
    C2StreamSampleRateInfo::output rate(0u);
    C2StreamChannelCountInfo::output channels(0u);
    C2StreamBitrateInfo::input bitrate(0u);
    C2FieldSupportedValues values;
    if (Supported(intf, C2ParamField(&rate, &rate.value), &values)) {
        if (values.type == C2FieldSupportedValues::VALUES && !values.values.empty()) {
            std::vector<uint32_t> list;
            for (const auto& v : values.values) list.push_back(v.u32);
            std::sort(list.begin(), list.end());
            caps->addDetail("sample-rate-ranges", Join(list).c_str());
        } else if (values.type == C2FieldSupportedValues::RANGE) {
            caps->addDetail("sample-rate-ranges", (Int(values.range.min.u32) + "-" + Int(values.range.max.u32)).c_str());
        }
    }
    if (Supported(intf, C2ParamField(&channels, &channels.value), &values) && values.type == C2FieldSupportedValues::RANGE) {
        // A string, as every capability detail from media_codecs.xml is
        // (MediaCodecInfo.AudioCapabilities and libmedia's native capabilities
        // read it with getString/findString).
        caps->addDetail("max-channel-count", Int(values.range.max.u32).c_str());
    }
    if (!encoder && Supported(intf, C2ParamField(&bitrate, &bitrate.value), &values) && values.type == C2FieldSupportedValues::RANGE) {
        caps->addDetail("bitrate-range", (Int(values.range.min.u32) + "-" + Int(values.range.max.u32)).c_str());
    }
    // Profiles and levels (AAC), mapped to the SDK's values as Codec2InfoBuilder does.
    C2StreamProfileLevelInfo::input profileLevel(0u);
    std::shared_ptr<C2Mapper::ProfileLevelMapper> mapper = C2Mapper::GetProfileLevelMapper(MIMETYPE_AUDIO_AAC);
    if (mapper && Supported(intf, C2ParamField(&profileLevel, &profileLevel.profile), &values) && values.type == C2FieldSupportedValues::VALUES) {
        for (const auto& v : values.values) {
            int32_t sdkProfile = 0;
            if (mapper->mapProfile(static_cast<C2Config::profile_t>(v.u32), &sdkProfile)) {
                caps->addProfileLevel(static_cast<uint32_t>(sdkProfile), 0);
            }
        }
    }
}

// Milestone 3: a video decoder's capabilities, as Codec2InfoBuilder.cpp
// gives them: its profiles, each with the highest level the component
// accepts for it (addSupportedProfileLevels: the profile set, then the
// level's current supported values), also as 10-bit profiles for AV1; the
// colour formats in Codec2InfoBuilder's order for c2.android codecs
// (flexible and planar YUV 4:2:0 forms first, then Surface, then the
// component's other pixel formats); and the picture limits a
// media_codecs.xml <Limit> would give, from the component's own picture
// size range: size-range, alignment and the 16x16 block size.
void DescribeVideo(const std::shared_ptr<C2ComponentInterface>& intf, MediaCodecInfo::CapabilitiesWriter* caps,
                   const std::string& mediaType) {
    C2StreamPictureSizeInfo::output size(0u, 0u, 0u);
    C2FieldSupportedValues widths, heights;
    if (Supported(intf, C2ParamField(&size, &size.width), &widths) && Supported(intf, C2ParamField(&size, &size.height), &heights) &&
        widths.type == C2FieldSupportedValues::RANGE && heights.type == C2FieldSupportedValues::RANGE) {
        caps->addDetail("size-range", (Int(widths.range.min.u32) + "x" + Int(heights.range.min.u32) + "-" +
                                       Int(widths.range.max.u32) + "x" + Int(heights.range.max.u32)).c_str());
        caps->addDetail("alignment", (Int(std::max(widths.range.step.u32, 1u)) + "x" + Int(std::max(heights.range.step.u32, 1u))).c_str());
    }
    caps->addDetail("block-size", "16x16");
    caps->addDetail("feature-adaptive-playback", 0);
    // Profiles and levels.
    std::shared_ptr<C2Mapper::ProfileLevelMapper> mapper = C2Mapper::GetProfileLevelMapper(mediaType);
    std::shared_ptr<C2Mapper::ProfileLevelMapper> tenBit =
            mediaType == MIMETYPE_VIDEO_AV1 ? C2Mapper::GetBitDepthProfileLevelMapper(mediaType, 10) : nullptr;
    C2StreamProfileLevelInfo::input pl(0u);
    C2FieldSupportedValues profiles;
    if (Supported(intf, C2ParamField(&pl, &pl.profile), &profiles) && profiles.type == C2FieldSupportedValues::VALUES) {
        for (const auto& value : profiles.values) {
            pl.profile = static_cast<C2Config::profile_t>(value.u32);
            std::vector<std::unique_ptr<C2SettingResult>> failures;
            intf->config_vb({&pl}, C2_DONT_BLOCK, &failures);
            std::vector<C2FieldSupportedValuesQuery> levels = {C2FieldSupportedValuesQuery::Current(C2ParamField(&pl, &pl.level))};
            if (intf->querySupportedValues_vb(levels, C2_DONT_BLOCK) != C2_OK || levels[0].status != C2_OK ||
                levels[0].values.type != C2FieldSupportedValues::VALUES || levels[0].values.values.empty()) {
                continue;
            }
            pl.level = static_cast<C2Config::level_t>(levels[0].values.values.back().u32);
            int32_t sdkProfile = 0, sdkLevel = 0;
            if (mapper && mapper->mapProfile(pl.profile, &sdkProfile) && mapper->mapLevel(pl.level, &sdkLevel)) {
                caps->addProfileLevel(static_cast<uint32_t>(sdkProfile), static_cast<uint32_t>(sdkLevel));
                if (tenBit && tenBit->mapProfile(pl.profile, &sdkProfile)) {
                    caps->addProfileLevel(static_cast<uint32_t>(sdkProfile), static_cast<uint32_t>(sdkLevel));
                }
            }
        }
    }
    // Colour formats.
    std::vector<int32_t> formats = {COLOR_FormatYUV420Flexible, COLOR_FormatYUV420Planar, COLOR_FormatYUV420SemiPlanar,
                                    COLOR_FormatYUV420PackedPlanar, COLOR_FormatYUV420PackedSemiPlanar, COLOR_FormatSurface};
    C2StreamPixelFormatInfo::output pixel(0u, 0u);
    C2FieldSupportedValues pixels;
    if (Supported(intf, C2ParamField(&pixel, &pixel.value), &pixels) && pixels.type == C2FieldSupportedValues::VALUES) {
        for (const auto& value : pixels.values) {
            if (value.u32 == HAL_PIXEL_FORMAT_YCBCR_P010 &&
                std::find(formats.begin(), formats.end(), COLOR_FormatYUVP010) == formats.end()) {
                formats.push_back(COLOR_FormatYUVP010);
            }
        }
    }
    for (int32_t format : formats) caps->addColorFormat(static_cast<uint32_t>(format));
}

// The H.264 encoder: what every encoder of Windows takes and the engine's
// input gives, at the most a camera here gives (1920x1080, 30 a second).
// Neither software-only nor accelerated is claimed: Windows decides which it is.
void DescribeAvcEncoder(MediaCodecInfo::CapabilitiesWriter* caps) {
    const std::string least = std::to_string(kEncoderLeastSide), most = std::to_string(kEncoderMostSide);
    caps->addDetail("size-range", (least + "x" + least + "-" + most + "x" + most).c_str());
    caps->addDetail("alignment", "2x2");
    caps->addDetail("block-size", "16x16");
    caps->addDetail("block-count-range", "16-8192");
    caps->addDetail("blocks-per-second-range", "16-245760");
    caps->addDetail("bitrate-range", "1-50000000");
    caps->addDetail("feature-bitrate-modes", "VBR,CBR");
    for (int32_t profile : {AVCProfileBaseline, AVCProfileConstrainedBaseline, AVCProfileMain, AVCProfileHigh})
        caps->addProfileLevel(static_cast<uint32_t>(profile), static_cast<uint32_t>(AVCLevel41));
    for (int32_t format : {COLOR_FormatSurface, COLOR_FormatYUV420Flexible, COLOR_FormatYUV420SemiPlanar, COLOR_FormatYUV420Planar})
        caps->addColorFormat(static_cast<uint32_t>(format));
}
void DescribeAacEncoder(MediaCodecInfo::CapabilitiesWriter* caps) {
    caps->addDetail("sample-rate-ranges", "8000,11025,12000,16000,22050,24000,32000,44100,48000");
    caps->addDetail("max-channel-count", "2");
    caps->addDetail("bitrate-range", "8000-320000");
    for (int32_t profile : {AACObjectLC, AACObjectHE, AACObjectELD}) caps->addProfileLevel(static_cast<uint32_t>(profile), 0);
}

}  // namespace

// static
// The original's, for MediaMetadataRetriever's decoders. Every codec here is software,
// and one that cannot take the format refuses it in configure(): the caller tries the next.
void MediaCodecList::findMatchingCodecs(const char* mime, bool encoder, uint32_t flags, const sp<AMessage>&, Vector<AString>* matches) {
    matches->clear();
    const sp<IMediaCodecList> list = getInstance();
    if (list == nullptr || (flags & kHardwareCodecsOnly)) return;
    for (ssize_t i = list->findCodecByType(mime, encoder, 0); i >= 0; i = list->findCodecByType(mime, encoder, static_cast<size_t>(i) + 1))
        matches->push(AString(list->getCodecInfo(static_cast<size_t>(i))->getCodecName()));
}

// static
sp<IMediaCodecList> MediaCodecList::getInstance() {
    static std::once_flag once;
    static sp<IMediaCodecList> list;
    // MediaCodecListWriter is MediaCodecList's to construct and read.
    std::call_once(once, [] {
        AndroDosMediaHostInit();
        std::shared_ptr<C2ComponentStore> store = GetCodec2PlatformComponentStore();
        std::vector<std::shared_ptr<const C2Component::Traits>> traits = store->listComponents();
        std::stable_sort(traits.begin(), traits.end(), [](const auto& a, const auto& b) {
            return a->rank != b->rank ? a->rank < b->rank : a->name < b->name;
        });
        MediaCodecListWriter writer;
        for (const auto& component : traits) {
            std::shared_ptr<C2ComponentInterface> intf;
            if (store->createInterface(component->name, &intf) != C2_OK || !intf) continue;
            const bool encoder = component->kind == C2Component::KIND_ENCODER;
            std::unique_ptr<MediaCodecInfoWriter> info = writer.addMediaCodecInfo();
            info->setName(component->name.c_str());
            for (const C2String& alias : component->aliases) info->addAlias(alias.c_str());
            info->setOwner("codec2::software");
            info->setAttributes(MediaCodecInfo::kFlagIsSoftwareOnly | (encoder ? MediaCodecInfo::kFlagIsEncoder : 0));
            info->setRank(component->rank);
            std::unique_ptr<MediaCodecInfo::CapabilitiesWriter> caps = info->addMediaType(component->mediaType.c_str());
            if (component->domain == C2Component::DOMAIN_AUDIO) DescribeAudio(intf, caps.get(), encoder);
            if (component->domain == C2Component::DOMAIN_VIDEO && !encoder) DescribeVideo(intf, caps.get(), component->mediaType);
        }
        for (const HostEncoderInfo& encoder : HostEncoders()) {
            std::unique_ptr<MediaCodecInfoWriter> info = writer.addMediaCodecInfo();
            info->setName(encoder.name);
            if (*encoder.alias) info->addAlias(encoder.alias);
            info->setOwner(encoder.video ? "androdos" : "codec2::software");
            info->setAttributes(MediaCodecInfo::kFlagIsEncoder | (encoder.video ? MediaCodecInfo::kFlagIsVendor : MediaCodecInfo::kFlagIsSoftwareOnly));
            info->setRank(encoder.rank);
            std::unique_ptr<MediaCodecInfo::CapabilitiesWriter> caps = info->addMediaType(encoder.mediaType);
            if (encoder.video) DescribeAvcEncoder(caps.get());
            else DescribeAacEncoder(caps.get());
        }
        std::vector<sp<MediaCodecInfo>> infos;
        writer.writeCodecInfos(&infos);
        sp<AMessage> settings = new AMessage;
        writer.writeGlobalSettings(settings);
        // One line per process: which apps build the codec list (the test
        // records it for every app run).
        std::fprintf(stderr, "ANDRODOS_MEDIA_CODEC_LIST codecs=%zu\n", infos.size());
        std::fflush(stderr);
        list = new HostCodecList(std::move(infos), settings);
    });
    return list;
}

}  // namespace android
