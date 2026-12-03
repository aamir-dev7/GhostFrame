#pragma once

#include <cstdint>
#include <vector>

struct CompositorCandidate {
    uint32_t processId = 0;
    uint32_t sessionId = 0;
    bool sessionKnown = false;
};

inline uint32_t SelectCompositorProcess(const std::vector<CompositorCandidate>& candidates, uint32_t targetSession,
                                        bool targetSessionKnown) {
    if (targetSessionKnown) {
        for (const CompositorCandidate& candidate : candidates) {
            if (candidate.sessionKnown && candidate.sessionId == targetSession)
                return candidate.processId;
        }
    }
    return candidates.size() == 1 ? candidates.front().processId : 0;
}

uint32_t FindCompositorProcessId(uint32_t processId);
