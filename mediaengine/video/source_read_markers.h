#pragma once

#include <d3d11.h>
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>

namespace ce::media {

class SourceReadSequencer {
public:
    uint64_t Issue() { return issued_.fetch_add(1, std::memory_order_relaxed) + 1; }
    void CompleteThrough(uint64_t sequence) {
        uint64_t current = completed_.load(std::memory_order_relaxed);
        while (sequence > current &&
               !completed_.compare_exchange_weak(current, sequence, std::memory_order_release,
                                                 std::memory_order_relaxed)) {
        }
        if (sequence <= current)
            return;
        if (HANDLE wake = wake_.load(std::memory_order_acquire))
            SetEvent(wake);
    }
    bool IsComplete(uint64_t sequence) const {
        return sequence != 0 && sequence <= completed_.load(std::memory_order_acquire);
    }
    void SetWakeEvent(HANDLE event) { wake_.store(event, std::memory_order_release); }
    uint64_t Issued() const { return issued_.load(std::memory_order_relaxed); }
    uint64_t Completed() const { return completed_.load(std::memory_order_acquire); }

private:
    std::atomic<uint64_t> issued_{0};
    std::atomic<uint64_t> completed_{0};
    std::atomic<HANDLE> wake_{nullptr};
};

struct SourceReadMarker {
    uint64_t sequence = 0;
    ID3D11Query* query = nullptr;
    ID3D11DeviceContext* context = nullptr;
};

size_t PollSourceReadMarkers(std::deque<SourceReadMarker>& markers, SourceReadSequencer& sequencer);

bool FinishSourceReadMarkers(std::deque<SourceReadMarker>& markers, SourceReadSequencer& sequencer,
                             DWORD timeoutMs, std::recursive_mutex& deviceLock);

void ReleaseSourceReadMarker(SourceReadMarker& marker);

}
