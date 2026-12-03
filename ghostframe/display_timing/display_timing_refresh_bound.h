#pragma once

#include <algorithm>
#include <cstdint>

struct RefreshBoundDecision {
    int64_t graphUs = 0;
    bool eligible = false;
    bool bounded = false;
    bool blankMissing = false;
};

class RefreshBoundedGraphTime {
public:
    static int64_t SlackUs(int64_t periodUs) { return periodUs / 16; }

    static int64_t BlankLeadUs(int64_t periodUs) { return std::min<int64_t>(500, periodUs / 8); }

    template <typename FirstBlank>
    RefreshBoundDecision Apply(int64_t reportedUs, bool synchronizedPresent, int64_t periodUs,
                               FirstBlank&& firstBlank) {
        RefreshBoundDecision decision;
        decision.graphUs = reportedUs;
        if (lastGraphUs_ > 0 && synchronizedPresent && periodUs > 0) {
            decision.eligible = true;
            const int64_t earliest = lastGraphUs_ + periodUs;
            if (reportedUs < earliest - SlackUs(periodUs)) {
                const int64_t from = std::max(reportedUs - BlankLeadUs(periodUs), lastGraphUs_ + 1);
                const int64_t until = std::max(reportedUs, lastGraphUs_) + periodUs + SlackUs(periodUs);
                const int64_t blank = firstBlank(from, until);
                if (blank > 0) {
                    const int64_t bound = std::max(reportedUs, std::min(earliest, blank));
                    if (bound > reportedUs) {
                        decision.graphUs = bound;
                        decision.bounded = true;
                    }
                } else {
                    decision.blankMissing = true;
                }
            }
        }
        lastGraphUs_ = std::max(lastGraphUs_, decision.graphUs);
        return decision;
    }

    void Reset() { lastGraphUs_ = 0; }

private:
    int64_t lastGraphUs_ = 0;
};
