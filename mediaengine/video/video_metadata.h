#pragma once

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/codec_par.h>
#include <libavutil/frame.h>
}

namespace ce::video_metadata {

inline constexpr int kDefaultHdrNominalPeakNits = 1000;
inline constexpr int kMinHdrNominalPeakNits = 100;
inline constexpr int kMaxHdrNominalPeakNits = 10000;

int ClampHdrNominalPeakNits(int nominalPeakNits);

int AddNominalHdrMetadataToCodecContext(AVCodecContext* codec, int nominalPeakNits);
int AddNominalHdrMetadataToFrame(AVFrame* frame, int nominalPeakNits);
int AddNominalHdrMetadataToCodecParameters(AVCodecParameters* parameters, int nominalPeakNits);

int NormalizeHdrCodecExtradata(AVCodecParameters* parameters, AVRational timeBase);

int NormalizeHdrPacketMetadata(AVPacket* packet, const AVCodecParameters* parameters, AVRational timeBase);

}
