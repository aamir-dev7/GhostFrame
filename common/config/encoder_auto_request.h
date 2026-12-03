#pragma once

#include <cctype>
#include <cstddef>
#include <iterator>
#include <string_view>
#include <vector>

namespace ce::encoder_auto {

enum class CodecFamily { kAv1, kHevc };

inline constexpr CodecFamily kFamiliesBestFirst[] = {CodecFamily::kAv1, CodecFamily::kHevc};

inline const char* CodecFamilyPrefix(CodecFamily family) {
    switch (family) {
        case CodecFamily::kAv1:
            return "av1";
        case CodecFamily::kHevc:
            return "hevc";
    }
    return "";
}

namespace detail {
inline bool EqualsInsensitive(std::string_view lhs, std::string_view rhs) {
    if (lhs.size() != rhs.size())
        return false;
    for (size_t index = 0; index < lhs.size(); ++index) {
        const int left = std::tolower(static_cast<unsigned char>(lhs[index]));
        if (left != std::tolower(static_cast<unsigned char>(rhs[index])))
            return false;
    }
    return true;
}
}

inline bool ParseAutoEncoderRequest(std::string_view encoder, std::vector<CodecFamily>* families) {
    if (detail::EqualsInsensitive(encoder, "auto")) {
        if (families)
            families->assign(std::begin(kFamiliesBestFirst), std::end(kFamiliesBestFirst));
        return true;
    }
    constexpr std::string_view kSuffix = "_auto";
    if (encoder.size() <= kSuffix.size() ||
        !detail::EqualsInsensitive(encoder.substr(encoder.size() - kSuffix.size()), kSuffix))
        return false;
    const std::string_view prefix = encoder.substr(0, encoder.size() - kSuffix.size());
    for (const CodecFamily family : kFamiliesBestFirst) {
        if (detail::EqualsInsensitive(prefix, CodecFamilyPrefix(family))) {
            if (families)
                families->assign(1, family);
            return true;
        }
    }
    return false;
}

inline bool IsAutoEncoderRequest(std::string_view encoder) {
    return ParseAutoEncoderRequest(encoder, nullptr);
}

}
