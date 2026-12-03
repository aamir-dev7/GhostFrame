#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

class DisplayInputRetrievalBursts {
public:
    struct Burst {
        uint32_t processId = 0;
        uint32_t threadId = 0;
        int64_t endTimestamp = 0;
        uint32_t retrievals = 0;
    };

    void SetMaximumGap(int64_t gap) noexcept { maximumGap_ = gap; }

    template <typename EmitFn>
    void Observe(uint32_t processId, uint32_t threadId, int64_t timestamp, EmitFn&& emit) {
        ++observed_;
        for (std::size_t i = 0; i < pending_.size(); ++i) {
            Burst& burst = pending_[i];
            if (burst.processId != processId || burst.threadId != threadId)
                continue;
            if (timestamp >= burst.endTimestamp && timestamp - burst.endTimestamp <= maximumGap_) {
                burst.endTimestamp = timestamp;
                ++burst.retrievals;
                return;
            }
            EmitBurst(burst, emit);
            burst = {processId, threadId, timestamp, 1};
            return;
        }
        if (pending_.size() >= kMaximumPendingThreads) {
            EmitBurst(pending_.front(), emit);
            pending_.erase(pending_.begin());
        }
        pending_.push_back({processId, threadId, timestamp, 1});
    }

    template <typename EmitFn>
    void FlushBefore(int64_t timestamp, EmitFn&& emit) {
        for (std::size_t i = 0; i < pending_.size();) {
            if (timestamp - pending_[i].endTimestamp > maximumGap_) {
                EmitBurst(pending_[i], emit);
                pending_.erase(pending_.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
    }

    bool empty() const noexcept { return pending_.empty(); }
    uint64_t observed() const noexcept { return observed_; }
    uint64_t emitted() const noexcept { return emitted_; }

private:
    static constexpr std::size_t kMaximumPendingThreads = 16;

    template <typename EmitFn>
    void EmitBurst(const Burst& burst, EmitFn& emit) {
        ++emitted_;
        emit(burst);
    }

    std::vector<Burst> pending_;
    int64_t maximumGap_ = 0;
    uint64_t observed_ = 0;
    uint64_t emitted_ = 0;
};
