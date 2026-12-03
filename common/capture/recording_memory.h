#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <shared_mutex>

#include "common/capture/detached_live_state.h"

struct SharedMemoryLayout;
struct ShmemBuffer;

namespace ce {

template <typename Barrier>
class BasicRecordingMemory {
public:
    class Publication {
    public:
        explicit Publication(BasicRecordingMemory& owner)
            : lock_(owner.publications_), layout_(owner.layout_.load(std::memory_order_acquire)) {}
        SharedMemoryLayout* operator->() const { return layout_; }
        explicit operator bool() const { return layout_ != nullptr; }

    private:
        std::shared_lock<Barrier> lock_;
        SharedMemoryLayout* layout_;
    };

    const SharedMemoryLayout* get() const { return layout_.load(std::memory_order_acquire); }
    const SharedMemoryLayout* operator->() const { return get(); }
    explicit operator bool() const { return get() != nullptr; }
    Publication Publish() { return Publication(*this); }
    ShmemBuffer* PixelBuffer() const { return pixels_.load(std::memory_order_acquire); }

    uint64_t Retarget(SharedMemoryLayout* layout, ShmemBuffer* pixels) {
        std::unique_lock lock(publications_);
        if (layout_.load(std::memory_order_relaxed) == layout && pixels_.load(std::memory_order_relaxed) == pixels)
            return 0;
        pixels_.store(pixels, std::memory_order_release);
        layout_.store(layout, std::memory_order_release);
        return ++generation_;
    }

    uint64_t Detach(const SharedMemoryLayout& fallbackLive, SharedMemoryLayout& detached) {
        return Detach(fallbackLive, detached, detached_live_state::CopyForDetachedSession);
    }

    template <typename CopyState>
    uint64_t Detach(const SharedMemoryLayout& fallbackLive, SharedMemoryLayout& detached, CopyState&& copyState) {
        std::unique_lock lock(publications_);
        const SharedMemoryLayout* current = layout_.load(std::memory_order_relaxed);
        if (current == &detached)
            return 0;
        copyState(current ? *current : fallbackLive, detached);
        layout_.store(&detached, std::memory_order_release);
        return ++generation_;
    }

    void InitializeIfEmpty(SharedMemoryLayout* layout) {
        if (!layout)
            return;
        std::unique_lock lock(publications_);
        if (!layout_.load(std::memory_order_relaxed)) {
            layout_.store(layout, std::memory_order_release);
            ++generation_;
        }
    }

private:
    Barrier publications_;
    std::atomic<SharedMemoryLayout*> layout_{nullptr};
    std::atomic<ShmemBuffer*> pixels_{nullptr};
    uint64_t generation_ = 0;
};

using RecordingMemory = BasicRecordingMemory<std::shared_mutex>;

}
