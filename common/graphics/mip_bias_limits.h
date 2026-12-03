#pragma once

#include <string>

#include "common/platform/strict_float_parse.h"

namespace ce::mip_bias {

inline constexpr float kMinBias = -16.0f;
inline constexpr float kMaxBias = 15.99f;

struct Limits {
    bool hasMin = false;
    bool hasMax = false;
    float min = kMinBias;
    float max = kMaxBias;

    bool Active() const {
        return hasMin || hasMax;
    }
};

inline bool IsUnsetLimitText(const std::string& text) {
    return text.empty() || text == "default";
}

inline bool TryParseLimit(const std::string& text, float& out) {
    if (IsUnsetLimitText(text)) {
        return false;
    }
    float value = 0.0f;
    if (!ce::TryParseFiniteFloat(text, value) || value < kMinBias || value > kMaxBias) {
        return false;
    }
    out = value;
    return true;
}

inline Limits ParseLimits(const std::string& minText, const std::string& maxText) {
    Limits limits;
    limits.hasMin = TryParseLimit(minText, limits.min);
    limits.hasMax = TryParseLimit(maxText, limits.max);
    if (limits.hasMin && limits.hasMax && limits.min > limits.max) {
        return {};
    }
    return limits;
}

inline float ApplyLimits(float bias, const Limits& limits) {
    if (limits.hasMin && bias < limits.min) {
        bias = limits.min;
    }
    if (limits.hasMax && bias > limits.max) {
        bias = limits.max;
    }
    return bias;
}

}
