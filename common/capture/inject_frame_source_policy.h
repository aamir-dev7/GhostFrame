#pragma once

#include <stdint.h>

namespace ce::inject_frame_source {

enum class Admission : uint8_t {
    kSessionSource,
    kSplitRendererCandidate,
    kForeign,
};

inline Admission Classify(uint32_t slotSourcePid, uint32_t sessionSourcePid, uint32_t claimRendererPid,
                          uint32_t claimClientPid) {
    if (sessionSourcePid == 0 || slotSourcePid == 0 || slotSourcePid == sessionSourcePid)
        return Admission::kSessionSource;
    if (claimRendererPid != 0 && claimRendererPid != claimClientPid && claimRendererPid == slotSourcePid &&
        claimClientPid == sessionSourcePid) {
        return Admission::kSplitRendererCandidate;
    }
    return Admission::kForeign;
}

inline const char* AdmissionName(Admission admission) {
    switch (admission) {
        case Admission::kSessionSource:
            return "session-source";
        case Admission::kSplitRendererCandidate:
            return "split-renderer";
        case Admission::kForeign:
            return "foreign";
    }
    return "unknown";
}

enum class ParentCheck : uint8_t {
    kDirectChild,
    kNotDirectChild,
    kUnavailable,
};

class SplitRendererVerificationCache {
public:
    struct Verdict {
        bool admitted = false;
        bool ranCheck = false;
        ParentCheck check = ParentCheck::kUnavailable;
    };

    template <typename Check>
    Verdict Verify(uint32_t rendererPid, uint32_t clientPid, Check&& check) {
        Verdict verdict;
        if (rendererPid == 0 || clientPid == 0 || rendererPid == clientPid)
            return verdict;
        if (!hasVerdict_ || rendererPid_ != rendererPid || clientPid_ != clientPid) {
            verdict.ranCheck = true;
            verdict.check = check(rendererPid, clientPid);
            if (verdict.check == ParentCheck::kUnavailable) {
                hasVerdict_ = false;
                return verdict;
            }
            rendererPid_ = rendererPid;
            clientPid_ = clientPid;
            verified_ = verdict.check == ParentCheck::kDirectChild;
            hasVerdict_ = true;
        } else {
            verdict.check = verified_ ? ParentCheck::kDirectChild : ParentCheck::kNotDirectChild;
        }
        verdict.admitted = verified_;
        return verdict;
    }

private:
    uint32_t rendererPid_ = 0;
    uint32_t clientPid_ = 0;
    bool verified_ = false;
    bool hasVerdict_ = false;
};

}
