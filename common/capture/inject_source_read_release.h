#pragma once

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <deque>
#include <mutex>
#include <utility>

#include "inject_frame_ring_lease.h"

namespace ce {

struct SourceReadReleaseWindow {
    uint32_t deferred = 0;
    uint32_t immediate = 0;
    uint32_t released = 0;
    uint32_t armFailures = 0;
    uint32_t maxPending = 0;
    int64_t maxHoldQpc = 0;
};

template <typename Token>
class SourceReadReleaseQueue final {
public:
    SourceReadReleaseQueue() noexcept : event_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {}
    ~SourceReadReleaseQueue() {
        for (Entry& entry : entries_)
            entry.lease.Abandon();
        entries_.clear();
        if (event_)
            CloseHandle(event_);
    }
    SourceReadReleaseQueue(const SourceReadReleaseQueue&) = delete;
    SourceReadReleaseQueue& operator=(const SourceReadReleaseQueue&) = delete;

    HANDLE CompletionEvent() const { return event_; }

    void Defer(InjectFrameRingLease&& lease, Token token, int64_t nowQpc) {
        if (!lease)
            return;
        InjectFrameRingLease owned = std::move(lease);
        std::lock_guard<std::mutex> lock(mutex_);
        if (token.Completed()) {
            ++window_.immediate;
            ++total_.immediate;
            owned.Reset();
            return;
        }
        if (!event_ || !token.ArmEvent(event_)) {
            ++window_.armFailures;
            ++total_.armFailures;
        }
        entries_.push_back(Entry{std::move(token), std::move(owned), nowQpc});
        ++window_.deferred;
        ++total_.deferred;
        const uint32_t pending = static_cast<uint32_t>(entries_.size());
        window_.maxPending = std::max(window_.maxPending, pending);
        total_.maxPending = std::max(total_.maxPending, pending);
    }

    size_t ReleaseCompleted(int64_t nowQpc) {
        std::lock_guard<std::mutex> lock(mutex_);
        size_t released = 0;
        for (auto it = entries_.begin(); it != entries_.end();) {
            if (!it->token.Completed()) {
                ++it;
                continue;
            }
            NoteHold(*it, nowQpc);
            it->lease.Reset();
            it = entries_.erase(it);
            ++released;
        }
        window_.released += static_cast<uint32_t>(released);
        total_.released += static_cast<uint32_t>(released);
        return released;
    }

    bool Drain(DWORD timeoutMs) {
        const ULONGLONG start = GetTickCount64();
        while (true) {
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            ReleaseCompleted(now.QuadPart);
            if (Pending() == 0)
                return true;
            const ULONGLONG elapsed = GetTickCount64() - start;
            if (!event_ || elapsed >= timeoutMs)
                return false;
            const DWORD wait = WaitForSingleObject(event_, timeoutMs - static_cast<DWORD>(elapsed));
            if (wait == WAIT_FAILED)
                return false;
        }
    }

    size_t Pending() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return entries_.size();
    }

    SourceReadReleaseWindow TakeWindow() {
        std::lock_guard<std::mutex> lock(mutex_);
        SourceReadReleaseWindow window = window_;
        window_ = {};
        return window;
    }

    SourceReadReleaseWindow Totals() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return total_;
    }

private:
    struct Entry {
        Token token;
        InjectFrameRingLease lease;
        int64_t deferredQpc = 0;
    };

    void NoteHold(const Entry& entry, int64_t nowQpc) {
        if (nowQpc <= 0 || entry.deferredQpc <= 0 || nowQpc < entry.deferredQpc)
            return;
        const int64_t hold = nowQpc - entry.deferredQpc;
        window_.maxHoldQpc = std::max(window_.maxHoldQpc, hold);
        total_.maxHoldQpc = std::max(total_.maxHoldQpc, hold);
    }

    HANDLE event_ = nullptr;
    mutable std::mutex mutex_;
    std::deque<Entry> entries_;
    SourceReadReleaseWindow window_;
    SourceReadReleaseWindow total_;
};

}
