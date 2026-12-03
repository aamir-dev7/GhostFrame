#pragma once

#include <d3d11.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace ce::media::gpu_stage {

enum class Path : uint8_t;

enum class TimelinePoint : uint8_t { Begin = 0, Converted, SourceRead, Done, Next };
inline constexpr size_t kTimelinePointCount = 5;
inline constexpr size_t kTimelineStepCount = kTimelinePointCount - 1;
const char* TimelineStepName(size_t step);

struct TimelineSample {
    bool disjoint = false;
    double gpuUs[kTimelineStepCount] = {};
    uint64_t cpuUs[kTimelineStepCount] = {};
};

TimelineSample MakeTimelineSample(const uint64_t (&gpuTicks)[kTimelinePointCount], uint64_t gpuFrequency,
                                  bool disjoint, const int64_t (&cpuQpc)[kTimelinePointCount], int64_t qpcFrequency);

class TimelineWindow {
public:
    void Add(const TimelineSample& sample, uint64_t nowMs);
    bool Due(uint64_t nowMs) const;
    uint32_t Count() const { return count_; }
    std::string TakeLine(Path path);

private:
    uint32_t count_ = 0;
    uint32_t gpuCount_ = 0;
    uint32_t disjoint_ = 0;
    double gpuSumUs_[kTimelineStepCount] = {};
    double gpuMaxUs_[kTimelineStepCount] = {};
    uint64_t cpuSumUs_[kTimelineStepCount] = {};
    uint64_t cpuMaxUs_[kTimelineStepCount] = {};
    uint64_t firstMs_ = 0;
};

class Timeline {
public:
    Timeline() = default;
    ~Timeline();
    Timeline(const Timeline&) = delete;
    Timeline& operator=(const Timeline&) = delete;

    void OnStageBegin(Path path, ID3D11Device* device, ID3D11DeviceContext* context, uint64_t nowMs,
                      int64_t nowQpc);
    void Mark(Path path, TimelinePoint point, ID3D11DeviceContext* context, int64_t nowQpc);
    bool Collect(ID3D11DeviceContext* context, int64_t qpcFrequency, TimelineSample* out, Path* path);
    void Reset();

private:
    enum class State : uint8_t { Idle, Recording, AwaitNext, Pending };

    bool EnsureQueries(ID3D11Device* device);
    void Stamp(TimelinePoint point, ID3D11DeviceContext* context, int64_t nowQpc);

    ID3D11Query* disjoint_ = nullptr;
    ID3D11Query* stamps_[kTimelinePointCount] = {};
    int64_t cpuQpc_[kTimelinePointCount] = {};
    State state_ = State::Idle;
    Path path_{};
    TimelinePoint next_ = TimelinePoint::Begin;
    uint64_t lastSampleMs_ = 0;
    bool sampled_ = false;
};

}
