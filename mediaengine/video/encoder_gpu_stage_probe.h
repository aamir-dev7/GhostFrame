#pragma once

#include <d3d11.h>

#include <cstddef>
#include <cstdint>
#include <string>

#include "encoder_gpu_timeline.h"

namespace ce::media::gpu_stage {

enum class Path : uint8_t { Fresh = 0, Repeat = 1, ScreenGrab = 2 };
inline constexpr size_t kPathCount = 3;
const char* PathName(Path path);

enum class Readiness : uint8_t { BeforeSend = 0, DuringSend = 1, AfterSend = 2 };
inline constexpr size_t kReadinessCount = 3;

struct Sample {
    double gpuSpanUs = -1.0;
    uint64_t submitToReadyUs = 0;
    uint64_t sendUs = 0;
    Readiness readiness = Readiness::AfterSend;
};

inline constexpr uint64_t kSampleIntervalMs = 1000;
inline constexpr uint32_t kWindowSamples = 5;
inline constexpr uint64_t kWindowMaxAgeMs = 10000;

class Window {
public:
    void Add(const Sample& sample, uint64_t nowMs);
    bool Due(uint64_t nowMs) const;
    uint32_t Count() const { return count_; }
    std::string TakeLine(Path path);

private:
    uint32_t count_ = 0;
    uint32_t spanCount_ = 0;
    uint32_t disjoint_ = 0;
    uint32_t readiness_[kReadinessCount] = {};
    double spanSumUs_ = 0.0;
    double spanMaxUs_ = 0.0;
    uint64_t readySumUs_ = 0;
    uint64_t readyMaxUs_ = 0;
    uint64_t sendSumUs_ = 0;
    uint64_t sendMaxUs_ = 0;
    uint64_t firstMs_ = 0;
};

class Probe {
public:
    Probe() = default;
    ~Probe();
    Probe(const Probe&) = delete;
    Probe& operator=(const Probe&) = delete;

    bool Begin(ID3D11Device* device, ID3D11DeviceContext* context, uint64_t nowMs);
    void End(ID3D11DeviceContext* context, int64_t nowQpc);
    void BeforeSend(ID3D11DeviceContext* context, int64_t nowQpc);
    void AfterSend(ID3D11DeviceContext* context, int64_t nowQpc, uint64_t sendUs);
    bool Collect(ID3D11DeviceContext* context, int64_t nowQpc, int64_t qpcFrequency, Sample* out);
    void Reset();
    bool Idle() const { return state_ == State::Idle; }

private:
    enum class State : uint8_t { Idle, Recording, Submitted, Sent };

    bool EnsureQueries(ID3D11Device* device);
    bool StageComplete(ID3D11DeviceContext* context) const;
    void ObserveReady(Readiness readiness, int64_t nowQpc);

    ID3D11Query* disjoint_ = nullptr;
    ID3D11Query* begin_ = nullptr;
    ID3D11Query* end_ = nullptr;
    ID3D11Query* event_ = nullptr;
    State state_ = State::Idle;
    bool readyObserved_ = false;
    Readiness readiness_ = Readiness::AfterSend;
    int64_t submitQpc_ = 0;
    int64_t readyQpc_ = 0;
    uint64_t sendUs_ = 0;
    uint64_t lastSampleMs_ = 0;
    bool sampled_ = false;
};

class Monitor {
public:
    void BeginStage(Path path, ID3D11Device* device, ID3D11DeviceContext* context);
    void EndStage(Path path, ID3D11DeviceContext* context);
    void MarkSourceRead(Path path, ID3D11DeviceContext* context);
    void MarkFrameDone(Path path, ID3D11DeviceContext* context);
    void BeforeSend(Path path, ID3D11DeviceContext* context);
    void AfterSend(Path path, ID3D11DeviceContext* context, uint64_t sendUs);
    bool TakeLogLine(Path path, ID3D11DeviceContext* context, std::string* line, bool flush = false);
    bool TakeTimelineLine(Path path, ID3D11DeviceContext* context, std::string* line, bool flush = false);
    void Reset();

private:
    Probe probes_[kPathCount];
    Window windows_[kPathCount];
    Timeline timeline_;
    TimelineWindow timelineWindows_[kPathCount];
};

}
