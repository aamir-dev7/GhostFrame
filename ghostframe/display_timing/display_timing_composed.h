#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <optional>

#include "display_timing_correlation.h"
#include "display_timing_policy.h"

struct ComposedFrame {
    uint32_t processId = 0;
    uint64_t associationId = 0;
    uint32_t submitSequence = 0;
    int64_t submitTimestamp = 0;
    int64_t presentStartTimestamp = 0;
    int64_t readyTimestamp = 0;
};

class ComposedPresentation {
public:
    static constexpr std::size_t kMaxReadyFrames = 64;

    void Begin(uint32_t processId, uint32_t compositorPid) {
        processId_ = processId;
        compositorPid_ = compositorPid;
        claimedAtBegin_ = claimed_;
        compositorPresents_ = 0;
        compositorFlips_ = 0;
        ready_.clear();
    }

    void End() {
        processId_ = 0;
        compositorPid_ = 0;
        ready_.clear();
    }

    bool active() const noexcept { return processId_ != 0; }
    uint32_t processId() const noexcept { return processId_; }
    uint32_t compositorPid() const noexcept { return compositorPid_; }
    uint32_t confirmedProcessId() const noexcept {
        return claimed_ != claimedAtBegin_ ? processId_ : 0;
    }
    bool IsCompositor(uint32_t processId) const noexcept {
        return compositorPid_ != 0 && processId == compositorPid_;
    }

    bool ObserveReady(uint32_t submitSequence, const SubmitAssociation& association, int64_t readyTimestamp,
                      int64_t maxAge) {
        if (!active() || association.processId != processId_ ||
            !IsPlausibleSubmitCompletion(association.timestamp, readyTimestamp, maxAge)) {
            return false;
        }
        for (const ComposedFrame& frame : ready_) {
            if (frame.associationId == association.associationId)
                return false;
        }
        if (ready_.size() >= kMaxReadyFrames) {
            ready_.pop_front();
            ++superseded_;
        }
        const ComposedFrame frame = {association.processId, association.associationId, submitSequence,
                                     association.timestamp, association.presentStartTimestamp, readyTimestamp};
        auto position = ready_.end();
        while (position != ready_.begin() && std::prev(position)->readyTimestamp > readyTimestamp)
            --position;
        ready_.insert(position, frame);
        ++readyObserved_;
        return true;
    }

    template <typename Claim>
    std::optional<ComposedFrame> TakeFrameShownBy(int64_t compositorSubmitTimestamp, Claim&& claim) {
        std::size_t newest = ready_.size();
        for (std::size_t i = 0; i < ready_.size() && ready_[i].readyTimestamp <= compositorSubmitTimestamp; ++i)
            newest = i;
        if (newest == ready_.size())
            return std::nullopt;
        const ComposedFrame frame = ready_[newest];
        superseded_ += newest;
        ready_.erase(ready_.begin(),
                     ready_.begin() + static_cast<std::deque<ComposedFrame>::difference_type>(newest + 1));
        if (!claim(frame)) {
            ++rejectedClaims_;
            return std::nullopt;
        }
        ++claimed_;
        return frame;
    }

    void PruneBefore(int64_t cutoff) {
        while (!ready_.empty() && ready_.front().readyTimestamp < cutoff)
            ready_.pop_front();
    }

    void NoteCompositorPresent() noexcept { ++compositorPresents_; }
    void NoteCompositorFlip() noexcept { ++compositorFlips_; }
    uint64_t compositorPresents() const noexcept { return compositorPresents_; }
    uint64_t compositorFlips() const noexcept { return compositorFlips_; }

    std::size_t pending() const noexcept { return ready_.size(); }
    uint64_t readyObserved() const noexcept { return readyObserved_; }
    uint64_t claimed() const noexcept { return claimed_; }
    uint64_t rejectedClaims() const noexcept { return rejectedClaims_; }
    uint64_t superseded() const noexcept { return superseded_; }

private:
    uint32_t processId_ = 0;
    uint32_t compositorPid_ = 0;
    std::deque<ComposedFrame> ready_;
    uint64_t readyObserved_ = 0;
    uint64_t claimed_ = 0;
    uint64_t claimedAtBegin_ = 0;
    uint64_t rejectedClaims_ = 0;
    uint64_t superseded_ = 0;
    uint64_t compositorPresents_ = 0;
    uint64_t compositorFlips_ = 0;
};
