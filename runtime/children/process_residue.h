#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ce::runtime {

struct ProcessResidueSample {
    uint32_t handles = 0;
    uint32_t threads = 0;
    uint32_t gdiObjects = 0;
    uint32_t userObjects = 0;
    uint64_t privateBytes = 0;
    uint64_t videoMemoryBytes = 0;
    bool videoMemoryKnown = false;
    std::vector<uint32_t> threadIds;
};

ProcessResidueSample SampleThisProcess();

std::string DescribeResidue(const ProcessResidueSample& before, const ProcessResidueSample& after);

std::string DescribeNewThreads(const ProcessResidueSample& before, const ProcessResidueSample& after,
                               const std::function<std::string(uint32_t)>& attribute = {}, size_t maxGroups = 8);

class ResidueMeter {
public:
    explicit ResidueMeter(std::function<ProcessResidueSample()> sample);

    void Starting();
    void Abandoned();
    std::optional<std::string> Ended();
    std::string NewThreadsOfLastReport() const;

    uint32_t Live() const { return live_; }

private:
    std::function<ProcessResidueSample()> sample_;
    ProcessResidueSample baseline_;
    ProcessResidueSample lastReport_;
    uint32_t live_ = 0;
    uint32_t sessionsSinceBaseline_ = 0;
};

}
