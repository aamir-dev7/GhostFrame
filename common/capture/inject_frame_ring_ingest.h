#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>

#include "common/capture/inject_frame_ring_lease.h"
#include "common/ipc/shared_defs.h"

namespace ce {

struct InjectFrameRingResync {
    bool faulted = false;
    uint32_t cursor = 0;
    uint32_t skipped = 0;
};

class InjectFrameRingIngestCursor final {
public:
    InjectFrameRingIngestCursor(FrameRingBuffer& ring, std::shared_ptr<InjectFrameRingLeaseState> leases) noexcept
        : ring_(ring),
          leases_(std::move(leases)),
          next_(ring.ingestIndex.load(std::memory_order_acquire)) {}

    InjectFrameRingIngestCursor(const InjectFrameRingIngestCursor&) = delete;
    InjectFrameRingIngestCursor& operator=(const InjectFrameRingIngestCursor&) = delete;

    uint32_t Next() const noexcept {
        return next_;
    }

    const FrameSlot& NextSlot() const noexcept {
        return ring_.slots[next_ % FRAME_RING_SIZE];
    }

    InjectFrameRingLease Take() {
        InjectFrameRingLease lease = leases_->Acquire(next_);
        Advance();
        return lease;
    }

    void Skip() noexcept {
        const uint32_t index = next_;
        Advance();
        leases_->Complete(index);
    }

    InjectFrameRingResync ResyncIfOverrun(uint32_t writeIndex) noexcept {
        if (static_cast<uint32_t>(writeIndex - next_) <= static_cast<uint32_t>(FRAME_RING_SIZE)) {
            return {};
        }
        InjectFrameRingResync resync;
        resync.faulted = true;
        resync.cursor = next_;
        const uint32_t newest = writeIndex - 1;
        next_ = newest;
        ring_.ingestIndex.store(next_, std::memory_order_release);
        for (uint32_t index = writeIndex - static_cast<uint32_t>(FRAME_RING_SIZE); index != newest; ++index) {
            leases_->Complete(index);
            ++resync.skipped;
        }
        return resync;
    }

private:
    void Advance() noexcept {
        ++next_;
        ring_.ingestIndex.store(next_, std::memory_order_release);
    }

    FrameRingBuffer& ring_;
    std::shared_ptr<InjectFrameRingLeaseState> leases_;
    uint32_t next_;
};

}
