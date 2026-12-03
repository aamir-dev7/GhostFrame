#pragma once

#include <cstring>

extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
}

namespace ce::media {

inline bool IsMatroskaMuxer(const AVFormatContext* formatContext) {
    return formatContext && formatContext->oformat && formatContext->oformat->name &&
           std::strstr(formatContext->oformat->name, "matroska") != nullptr;
}

inline bool RequireMicrosecondMatroskaTimestampPrecision(AVFormatContext* formatContext) {
    if (!IsMatroskaMuxer(formatContext) || !formatContext->priv_data) {
        return true;
    }
    av_opt_set(formatContext->priv_data, "timestamp_precision", "1000", 0);
    return true;
}

}
