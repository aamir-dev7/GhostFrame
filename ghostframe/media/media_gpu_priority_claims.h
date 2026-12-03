#pragma once

#include <functional>
#include <optional>
#include <vector>

namespace ce::media_gpu_priority {

using SetProcessClassFn = std::function<long(int priorityClass)>;

struct ClaimResult {
    bool added = false;
    bool started = false;
    bool priorKnown = false;
    int priorClass = -1;
    int claimants = 0;
};

struct ReleaseResult {
    bool released = false;
    int claimants = 0;
    bool attempted = false;
    bool restored = false;
    long status = 0;
    int restoredClass = -1;
    bool priorUnknown = false;
};

class GpuSchedulingPriorityClaims {
public:
    explicit GpuSchedulingPriorityClaims(SetProcessClassFn setClass);

    ClaimResult Claim(const void* claimant, std::optional<int> classBeforeChange);
    ReleaseResult Release(const void* claimant);

private:
    SetProcessClassFn setClass_;
    std::vector<const void*> claimants_;
    bool priorKnown_ = false;
    int priorClass_ = -1;
};

}

void RestoreMediaGpuSchedulingPriority();
