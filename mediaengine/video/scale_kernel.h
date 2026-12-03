#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ce::video_scale {

struct KernelSpec {
    uint32_t lobes = 2;
    float sideLobeGain = 1.0f;
};

KernelSpec KernelSpecFromConfig(const std::string& quality, int sharpness);
const char* DescribeKernel(const KernelSpec& spec);

double KernelWeight(double x, const KernelSpec& spec);

struct AxisTable {
    uint32_t inSize = 0;
    uint32_t outSize = 0;
    uint32_t taps = 0;
    double stretch = 1.0;
    std::vector<int32_t> first;
    std::vector<uint32_t> lobeBegin;
    std::vector<uint32_t> lobeEnd;
    std::vector<float> weights;
};

AxisTable BuildAxisTable(uint32_t inSize, uint32_t outSize, const KernelSpec& spec);

std::vector<float> PackAxisTable(const AxisTable& table);
inline uint32_t PackedAxisStride(const AxisTable& table) {
    return 1u + table.taps / 4u;
}

enum class PassOrder : uint8_t { kHorizontalFirst, kVerticalFirst };

enum class IntermediatePrecision : uint8_t { kUnorm10, kUnorm16 };

inline IntermediatePrecision ScaleIntermediatePrecision(uint32_t sourceBits, uint32_t outputBits) {
    return (sourceBits <= 8 || outputBits <= 8) ? IntermediatePrecision::kUnorm10 : IntermediatePrecision::kUnorm16;
}

struct ScalePlan {
    bool scaleX = false;
    bool scaleY = false;
    PassOrder order = PassOrder::kHorizontalFirst;
    uint32_t intermediateWidth = 0;
    uint32_t intermediateHeight = 0;
    IntermediatePrecision precision = IntermediatePrecision::kUnorm16;
    AxisTable horizontal;
    AxisTable vertical;
    uint64_t estimatedTaps = 0;
};

ScalePlan PlanScale(uint32_t inWidth, uint32_t inHeight, uint32_t outWidth, uint32_t outHeight,
                    const KernelSpec& spec, uint32_t sourceBits, uint32_t outputBits);

}
