// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// See aac_encoder.h.
#include "aac_encoder.h"

#include <aacenc_lib.h>
#include <algorithm>

namespace android {

std::unique_ptr<AacEncoder> AacEncoder::Create(const Config& config, status_t* error) {
    std::unique_ptr<AacEncoder> encoder(new AacEncoder());
    *error = encoder->open(config);
    return *error == OK ? std::move(encoder) : nullptr;
}

AacEncoder::~AacEncoder() {
    if (mEncoder) aacEncClose(&mEncoder);
}

status_t AacEncoder::open(const Config& config) {
    if (aacEncOpen(&mEncoder, 0, static_cast<UINT>(config.channels)) != AACENC_OK) return NO_INIT;
    const auto set = [this](AACENC_PARAM what, int value) { return aacEncoder_SetParam(mEncoder, what, static_cast<UINT>(value)) == AACENC_OK; };
    if (!set(AACENC_AOT, config.profile) || !set(AACENC_SAMPLERATE, config.rate) || !set(AACENC_BITRATE, config.bitrate) ||
        !set(AACENC_CHANNELMODE, config.channels == 1 ? MODE_1 : MODE_2) ||
        !set(AACENC_TRANSMUX, config.adts ? TT_MP4_ADTS : TT_MP4_RAW) ||
        aacEncEncode(mEncoder, nullptr, nullptr, nullptr, nullptr) != AACENC_OK) {
        return BAD_VALUE;
    }
    AACENC_InfoStruct info{};
    if (aacEncInfo(mEncoder, &info) != AACENC_OK) return UNKNOWN_ERROR;
    mFrameLength = info.frameLength;
    mDelay = info.nDelay;
    mOut.resize(std::max<size_t>(info.maxOutBufBytes, 8192));
    mSpecific.assign(info.confBuf, info.confBuf + info.confSize);
    return OK;
}

int AacEncoder::bitrate() const { return static_cast<int>(aacEncoder_GetParam(mEncoder, AACENC_BITRATE)); }

status_t AacEncoder::encode(const int16_t* samples, size_t count, const Put& put) { return run(samples, static_cast<int>(count), put); }
status_t AacEncoder::finish(const Put& put) { return run(nullptr, -1, put); }

status_t AacEncoder::run(const int16_t* samples, int count, const Put& put) {
    AACENC_InArgs in{};
    in.numInSamples = count;
    for (;;) {
        void* inBuffer = const_cast<int16_t*>(samples);
        void* outBuffer = mOut.data();
        INT inId = IN_AUDIO_DATA, inSize = std::max(in.numInSamples, 0) * 2, inElement = 2;
        INT outId = OUT_BITSTREAM_DATA, outSize = static_cast<INT>(mOut.size()), outElement = 1;
        AACENC_BufDesc input{1, &inBuffer, &inId, &inSize, &inElement};
        AACENC_BufDesc output{1, &outBuffer, &outId, &outSize, &outElement};
        AACENC_OutArgs out{};
        const AACENC_ERROR error = aacEncEncode(mEncoder, &input, &output, &in, &out);
        if (error == AACENC_ENCODE_EOF) return OK;
        if (error != AACENC_OK) return UNKNOWN_ERROR;
        if (out.numOutBytes > 0) {
            const status_t written = put(mOut.data(), static_cast<size_t>(out.numOutBytes));
            if (written != OK) return written;
        }
        if (in.numInSamples < 0) continue;  // until the encoder's end of file
        samples += out.numInSamples;
        in.numInSamples -= out.numInSamples;
        if (in.numInSamples <= 0) return OK;
        if (out.numInSamples == 0 && out.numOutBytes == 0) return UNKNOWN_ERROR;
    }
}

}  // namespace android
