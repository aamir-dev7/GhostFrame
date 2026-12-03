#pragma once

#include "sensor_plugin.h"
#include "sensor_selection_policy.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct HardwareSensorsConfig;

namespace ce::hardware_sensors {

using MetricMask = uint32_t;
inline constexpr MetricMask MetricBit(size_t metric) { return MetricMask{1} << metric; }

class NativeSensorProvider {
public:
    virtual ~NativeSensorProvider() = default;
    virtual const char* Name() const = 0;
    virtual MetricMask Metrics() const = 0;
    virtual void Sample(HardwareSensorSnapshot& snapshot) = 0;
};

struct NvmlApi {
    void* module = nullptr;
    int (*init)() = nullptr;
    int (*shutdown)() = nullptr;
    int (*deviceGetCount)(unsigned int*) = nullptr;
    int (*deviceGetHandleByIndex)(unsigned int, void**) = nullptr;
    int (*deviceGetName)(void*, char*, unsigned int) = nullptr;
    int (*deviceGetTemperature)(void*, int, unsigned int*) = nullptr;
    int (*deviceGetPowerUsage)(void*, unsigned int*) = nullptr;
    int (*deviceGetClockInfo)(void*, int, unsigned int*) = nullptr;
};
NvmlApi LoadSystemNvml();
std::unique_ptr<NativeSensorProvider> OpenNvmlProvider(const NvmlApi& api, unsigned int hardwareAdapters);
unsigned int CountHardwareAdapters();

struct CpuClockSample {
    bool valid = false;
    float averageMHz = 0.0f;
    float maximumMHz = 0.0f;
};
struct LogicalProcessorPerformance {
    uint16_t group = 0;
    uint8_t number = 0;
    uint8_t efficiencyClass = 0;
    double performancePercent = 0.0;
};
bool ParseProcessorInstance(const wchar_t* name, uint16_t* group, uint8_t* number);
CpuClockSample ReduceCpuClocks(double nominalMHz, const std::vector<LogicalProcessorPerformance>& processors);
std::unique_ptr<NativeSensorProvider> OpenCpuClockProvider(std::function<CpuClockSample()> read = {});

enum class MetricSource : uint8_t { Off, Native, Bridge, Unavailable };
struct SourcePlan {
    std::array<MetricSource, policy::kMetricCount> sources{};
    std::array<int, policy::kMetricCount> provider{};
    bool bridgeNeeded = false;
};

SourcePlan PlanSources(const HardwareSensorsConfig& config, const std::vector<MetricMask>& providerMetrics,
                       HardwareSensorsConfig* bridgeSelectors);
std::string DescribeSourcePlan(const SourcePlan& plan, const std::vector<std::string>& providerNames);

class HardwareSensorSources {
public:
    using ProviderFactory = std::function<std::vector<std::unique_ptr<NativeSensorProvider>>()>;
    explicit HardwareSensorSources(const HardwareSensorsConfig& config, ProviderFactory factory = {});
    ~HardwareSensorSources();
    HardwareSensorSources(const HardwareSensorSources&) = delete;
    HardwareSensorSources& operator=(const HardwareSensorSources&) = delete;

    bool Start();
    void Poll();
    HardwareSensorSnapshot GetSnapshot() const;
    const SourcePlan& Plan() const { return plan_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    SourcePlan plan_;
};

}
