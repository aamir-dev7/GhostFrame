#pragma once

#include <cstring>

extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
}

namespace ce::media {

inline constexpr int kCrashSafeClusterMs = 1000;
inline constexpr int64_t kCrashSafeFragmentUs = 1000000;
inline constexpr const char* kFragmentedMp4Flags = "+frag_keyframe+empty_moov+default_base_moof+delay_moov";

inline bool IsMp4FamilyMuxer(const AVFormatContext* formatContext) {
    if (!formatContext || !formatContext->oformat || !formatContext->oformat->name)
        return false;
    const char* name = formatContext->oformat->name;
    return std::strcmp(name, "mp4") == 0 || std::strcmp(name, "mov") == 0;
}

inline bool ApplyCrashSafeMuxing(AVFormatContext* formatContext, bool fragmentedMp4) {
    if (!formatContext || !formatContext->oformat || !formatContext->priv_data)
        return true;
    if (formatContext->oformat->name && std::strstr(formatContext->oformat->name, "matroska") != nullptr)
        return av_opt_set_int(formatContext->priv_data, "cluster_time_limit", kCrashSafeClusterMs, 0) >= 0;
    if (fragmentedMp4 && IsMp4FamilyMuxer(formatContext)) {
        return av_opt_set(formatContext->priv_data, "movflags", kFragmentedMp4Flags, 0) >= 0 &&
               av_opt_set_int(formatContext->priv_data, "frag_duration", kCrashSafeFragmentUs, 0) >= 0;
    }
    return true;
}

}
