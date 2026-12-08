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
// profile/levels (Codec2Mapper, as Codec2InfoBuilder maps them).
#include <media/stagefright/MediaCodecList.h>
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

}  // namespace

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
