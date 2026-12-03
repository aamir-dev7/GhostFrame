#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

#include "common/ipc/shared_defs.h"

namespace ce {

inline void CompleteInjectFrameRingSlot(FrameRingBuffer& ring, uint32_t ringIndex) noexcept {
    const uint32_t readIndex = ring.readIndex.load(std::memory_order_acquire);
    const uint32_t writeIndex = ring.writeIndex.load(std::memory_order_acquire);
    const uint32_t depth = writeIndex - readIndex;
    const uint32_t offset = ringIndex - readIndex;
    if (depth == 0 || depth > static_cast<uint32_t>(FRAME_RING_SIZE) || offset >= depth) {
        return;
    }

    ring.slots[ringIndex % FRAME_RING_SIZE].valid.store(0, std::memory_order_release);

    for (uint32_t attempts = 0; attempts < static_cast<uint32_t>(FRAME_RING_SIZE); ++attempts) {
        uint32_t current = ring.readIndex.load(std::memory_order_acquire);
        const uint32_t published = ring.writeIndex.load(std::memory_order_acquire);
        if (current == published || ring.slots[current % FRAME_RING_SIZE].valid.load(std::memory_order_acquire) != 0) {
            break;
        }
        ring.readIndex.compare_exchange_weak(current, current + 1, std::memory_order_release,
                                             std::memory_order_acquire);
    }
}

inline bool DiscardUnreadInjectFrameRingSlots(FrameRingBuffer& ring, uint32_t& discarded) noexcept {
    discarded = 0;
    const uint32_t readIndex = ring.readIndex.load(std::memory_order_acquire);
    const uint32_t ingestIndex = ring.ingestIndex.load(std::memory_order_acquire);
    const uint32_t writeIndex = ring.writeIndex.load(std::memory_order_acquire);
    if (!IsFrameRingWindowValid(writeIndex, readIndex) ||
        static_cast<uint32_t>(ingestIndex - readIndex) > static_cast<uint32_t>(writeIndex - readIndex)) {
        return false;
    }

    for (uint32_t index = ingestIndex; index != writeIndex; ++index) {
        CompleteInjectFrameRingSlot(ring, index);
        ++discarded;
    }
    ring.ingestIndex.store(writeIndex, std::memory_order_release);
    return true;
}

class InjectFrameRingLeaseState;

class InjectFrameRingLease final {
public:
    InjectFrameRingLease() = default;
    InjectFrameRingLease(const InjectFrameRingLease&) = delete;
    InjectFrameRingLease& operator=(const InjectFrameRingLease&) = delete;

    InjectFrameRingLease(InjectFrameRingLease&& other) noexcept
        : state_(std::move(other.state_)),
          sharedLease_(std::move(other.sharedLease_)),
          ringIndex_(other.ringIndex_) {
        other.ringIndex_ = 0;
    }

    InjectFrameRingLease& operator=(InjectFrameRingLease&& other) noexcept {
        if (this != &other) {
            Reset();
            state_ = std::move(other.state_);
            sharedLease_ = std::move(other.sharedLease_);
            ringIndex_ = other.ringIndex_;
            other.ringIndex_ = 0;
        }
        return *this;
    }

    ~InjectFrameRingLease() {
        Reset();
    }

    explicit operator bool() const noexcept {
        return static_cast<bool>(state_) || static_cast<bool>(sharedLease_);
    }

    uint32_t RingIndex() const noexcept {
        return ringIndex_;
    }

    void Reset() noexcept;

    InjectFrameRingLease Share() {
        if (!*this)
            return {};
        if (!sharedLease_) {
            const uint32_t index = ringIndex_;
            sharedLease_ = std::make_shared<InjectFrameRingLease>(std::move(*this));
            ringIndex_ = index;
        }
        InjectFrameRingLease lease;
        lease.sharedLease_ = sharedLease_;
        lease.ringIndex_ = ringIndex_;
        return lease;
    }

    void Abandon() noexcept {
        if (sharedLease_)
            sharedLease_->Abandon();
        state_.reset();
        sharedLease_.reset();
        ringIndex_ = 0;
    }

private:
    friend class InjectFrameRingLeaseState;

    InjectFrameRingLease(std::shared_ptr<InjectFrameRingLeaseState> state, uint32_t ringIndex) noexcept
        : state_(std::move(state)),
          ringIndex_(ringIndex) {}

    std::shared_ptr<InjectFrameRingLeaseState> state_;
    std::shared_ptr<InjectFrameRingLease> sharedLease_;
    uint32_t ringIndex_ = 0;
};

class InjectFrameRingLeaseState final : public std::enable_shared_from_this<InjectFrameRingLeaseState> {
public:
    explicit InjectFrameRingLeaseState(FrameRingBuffer* ring) noexcept : ring_(ring) {}

    InjectFrameRingLease Acquire(uint32_t ringIndex) {
        return InjectFrameRingLease(shared_from_this(), ringIndex);
    }

    void Complete(uint32_t ringIndex) noexcept {
        FrameRingBuffer* ring = ring_.load(std::memory_order_acquire);
        if (ring) {
            CompleteInjectFrameRingSlot(*ring, ringIndex);
        }
    }

    void Detach() noexcept {
        ring_.store(nullptr, std::memory_order_release);
    }

private:
    std::atomic<FrameRingBuffer*> ring_{nullptr};
};

inline void InjectFrameRingLease::Reset() noexcept {
    sharedLease_.reset();
    if (state_) {
        state_->Complete(ringIndex_);
        state_.reset();
    }
    ringIndex_ = 0;
}

}
