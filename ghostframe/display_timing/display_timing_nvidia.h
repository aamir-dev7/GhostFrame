#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <unordered_map>

class NvidiaFlipAnnouncementDecoder {
public:
    static constexpr std::size_t kDiscoverySamples = 64;
    static constexpr std::size_t kDiscoveryQuorum = 58;
    static constexpr std::size_t kMaxDiscoveryAttempts = 8;
    static constexpr std::size_t kMaxConsecutiveRejects = 64;
    static constexpr std::size_t kMaxPayloadSlots = 64;
    static constexpr int64_t kMaxAheadUs = 200'000;
    static constexpr int64_t kMaxBehindUs = 1'000;

    void SetQpcFrequency(int64_t frequency) { qpcFrequency_ = frequency; }

    int64_t Decode(const void* payload, std::size_t payloadBytes, int64_t eventQpc) {
        if (!payload || qpcFrequency_ <= 0 || payloadBytes < sizeof(uint64_t))
            return 0;
        if (located_)
            return DecodeLocated(payload, payloadBytes, eventQpc);
        if (attempts_ >= kMaxDiscoveryAttempts)
            return 0;
        return Discover(payload, payloadBytes, eventQpc);
    }

    void Reset() {
        located_ = false;
        offset_ = 0;
        attempts_ = 0;
        rejected_ = 0;
        consecutiveRejects_ = 0;
        ClearDiscoveryWindow();
    }

    bool located() const noexcept { return located_; }
    bool abandoned() const noexcept { return !located_ && attempts_ >= kMaxDiscoveryAttempts; }
    std::size_t offset() const noexcept { return offset_; }
    uint64_t rejected() const noexcept { return rejected_; }

private:
    static int64_t ReadAt(const void* payload, std::size_t payloadBytes, std::size_t offset) {
        if (offset + sizeof(uint64_t) > payloadBytes)
            return 0;
        uint64_t value = 0;
        std::memcpy(&value, static_cast<const unsigned char*>(payload) + offset, sizeof(value));
        return value > static_cast<uint64_t>(INT64_MAX) ? 0 : static_cast<int64_t>(value);
    }

    bool Plausible(int64_t candidate, int64_t eventQpc) const {
        if (candidate <= 0)
            return false;
        const int64_t delta = candidate - eventQpc;
        return delta <= (kMaxAheadUs * qpcFrequency_) / 1'000'000 &&
               delta >= -(kMaxBehindUs * qpcFrequency_) / 1'000'000;
    }

    int64_t DecodeLocated(const void* payload, std::size_t payloadBytes, int64_t eventQpc) {
        const int64_t candidate = ReadAt(payload, payloadBytes, offset_);
        if (Plausible(candidate, eventQpc)) {
            consecutiveRejects_ = 0;
            return candidate;
        }
        ++rejected_;
        if (++consecutiveRejects_ >= kMaxConsecutiveRejects) {
            located_ = false;
            consecutiveRejects_ = 0;
            ClearDiscoveryWindow();
        }
        return 0;
    }

    int64_t Discover(const void* payload, std::size_t payloadBytes, int64_t eventQpc) {
        const std::size_t slots = std::min(kMaxPayloadSlots, (payloadBytes - sizeof(uint64_t)) / sizeof(uint32_t) + 1);
        std::size_t plausibleSlots = 0;
        int64_t onlyCandidate = 0;
        for (std::size_t slot = 0; slot < slots; ++slot) {
            const int64_t candidate = ReadAt(payload, payloadBytes, slot * sizeof(uint32_t));
            if (Plausible(candidate, eventQpc)) {
                ++hits_[slot];
                ++plausibleSlots;
                onlyCandidate = candidate;
            }
        }
        const int64_t provisional = plausibleSlots == 1 ? onlyCandidate : 0;
        if (++observed_ < kDiscoverySamples)
            return provisional;

        std::size_t bestSlot = 0;
        uint16_t bestHits = 0;
        for (std::size_t slot = 0; slot < kMaxPayloadSlots; ++slot) {
            if (hits_[slot] > bestHits) {
                bestHits = hits_[slot];
                bestSlot = slot;
            }
        }
        if (bestHits >= kDiscoveryQuorum) {
            located_ = true;
            offset_ = bestSlot * sizeof(uint32_t);
            consecutiveRejects_ = 0;
        } else {
            ++attempts_;
        }
        ClearDiscoveryWindow();
        return provisional;
    }

    void ClearDiscoveryWindow() {
        hits_.fill(0);
        observed_ = 0;
    }

    std::array<uint16_t, kMaxPayloadSlots> hits_{};
    std::size_t observed_ = 0;
    std::size_t attempts_ = 0;
    std::size_t offset_ = 0;
    std::size_t consecutiveRejects_ = 0;
    uint64_t rejected_ = 0;
    int64_t qpcFrequency_ = 0;
    bool located_ = false;
};

struct NvidiaFlipDelay {
    int64_t delay = 0;
    bool matched = false;
};

class NvidiaFlipDelayTracker {
public:
    void ObserveAnnouncement(uint32_t threadId, int64_t eventQpc, int64_t announcedQpc) {
        if (announcedQpc <= 0)
            return;
        const int64_t delay = announcedQpc > eventQpc ? announcedQpc - eventQpc : 0;
        requests_.emplace(threadId, PendingRequest{{delay, true}, eventQpc});
    }

    NvidiaFlipDelay TakeFlipDelay(uint32_t threadId) {
        const auto it = requests_.find(threadId);
        if (it == requests_.end())
            return {};
        const NvidiaFlipDelay result = it->second.delay;
        requests_.clear();
        return result;
    }

    void PruneBefore(int64_t cutoff) {
        for (auto it = requests_.begin(); it != requests_.end();)
            it = it->second.eventTimestamp < cutoff ? requests_.erase(it) : std::next(it);
    }

    void Clear() { requests_.clear(); }

    std::size_t pendingRequestCount() const noexcept { return requests_.size(); }

private:
    struct PendingRequest {
        NvidiaFlipDelay delay;
        int64_t eventTimestamp = 0;
    };

    std::unordered_map<uint32_t, PendingRequest> requests_;
};

class NvidiaFlipSchedule {
public:
    void SetQpcFrequency(int64_t frequency) { decoder_.SetQpcFrequency(frequency); }

    void ObserveRequest(uint32_t threadId, const void* payload, std::size_t payloadBytes, int64_t eventQpc) {
        ++received_;
        const int64_t announcedQpc = decoder_.Decode(payload, payloadBytes, eventQpc);
        if (announcedQpc == 0) {
            ++undecodable_;
            return;
        }
        flips_.ObserveAnnouncement(threadId, eventQpc, announcedQpc);
    }

    NvidiaFlipDelay TakeFlipDelay(uint32_t threadId, bool apply = true) {
        const NvidiaFlipDelay announced = flips_.TakeFlipDelay(threadId);
        if (!apply || !announced.matched)
            return apply ? announced : NvidiaFlipDelay{};
        ++applied_;
        delayTotal_ += announced.delay;
        delayMax_ = std::max(delayMax_, announced.delay);
        return announced;
    }

    void PruneBefore(int64_t cutoff) { flips_.PruneBefore(cutoff); }

    void Clear() {
        flips_.Clear();
        decoder_.Reset();
    }

    const NvidiaFlipAnnouncementDecoder& decoder() const noexcept { return decoder_; }
    uint64_t received() const noexcept { return received_; }
    uint64_t undecodable() const noexcept { return undecodable_; }
    uint64_t applied() const noexcept { return applied_; }
    int64_t delayTotal() const noexcept { return delayTotal_; }
    int64_t delayMax() const noexcept { return delayMax_; }

private:
    NvidiaFlipAnnouncementDecoder decoder_;
    NvidiaFlipDelayTracker flips_;
    uint64_t received_ = 0;
    uint64_t undecodable_ = 0;
    uint64_t applied_ = 0;
    int64_t delayTotal_ = 0;
    int64_t delayMax_ = 0;
};
