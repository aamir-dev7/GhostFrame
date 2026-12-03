#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

enum class FrameTimeSource : uint32_t {
    DisplayChange = 0,
    Presentation = 1,
};

enum class DisplayTimingStatus : uint32_t {
    Unavailable = 0,
    Starting = 1,
    Active = 2,
    AccessDenied = 3,
    Failed = 4,
};

static constexpr std::size_t DISPLAY_TIMING_RING_SIZE = 512;
static constexpr std::size_t DISPLAY_INPUT_RING_SIZE = 256;

inline int64_t DisplayTimingQpcToUs(int64_t ticks, int64_t frequency) {
    if (ticks <= 0 || frequency <= 0)
        return 0;
    return (ticks / frequency) * 1'000'000 + ((ticks % frequency) * 1'000'000) / frequency;
}

inline int64_t DisplayTimingUsToQpc(int64_t microseconds, int64_t frequency) {
    if (microseconds <= 0 || frequency <= 0)
        return 0;
    return (microseconds / 1'000'000) * frequency +
           ((microseconds % 1'000'000) * frequency) / 1'000'000;
}

#pragma pack(push, 8)

enum : uint32_t {
    kDisplayTimingScreenTimeResolved = 1u << 0,
    kDisplayTimingGraphTimeRefreshBounded = 1u << 1,
    kDisplayTimingComposed = 1u << 2,
};

struct DisplayTimingSample {
    std::atomic<uint64_t> sequence{0};
    std::atomic<int64_t> screenTimeUs{0};
    std::atomic<int64_t> presentStartTimeUs{0};
    std::atomic<uint32_t> flags{0};
    std::atomic<int64_t> graphTimeUs{0};
};

struct DisplayTimingMilestoneTimes {
    int64_t submitTimeUs = 0;
    int64_t readyTimeUs = 0;
    int64_t programmedTimeUs = 0;
};

struct DisplayTimingMilestones {
    std::atomic<int64_t> submitTimeUs{0};
    std::atomic<int64_t> readyTimeUs{0};
    std::atomic<int64_t> programmedTimeUs{0};
};

struct DisplayTimingFlipRecord {
    int64_t screenTimeUs = 0;
    int64_t presentStartTimeUs = 0;
    DisplayTimingMilestoneTimes milestones;
    bool composed = false;
};

struct DisplayInputRetrievalSample {
    std::atomic<uint64_t> sequence{0};
    std::atomic<int64_t> timeUs{0};
    std::atomic<uint32_t> threadId{0};
};

struct SharedDisplayTiming {
    DisplayTimingSample samples[DISPLAY_TIMING_RING_SIZE]{};

    alignas(64) std::atomic<uint64_t> writeSequence{0};
    alignas(64) std::atomic<uint64_t> publicationGeneration{0};
    std::atomic<int64_t> lastPublishQpcUs{0};
    std::atomic<uint32_t> sourcePid{0};
    std::atomic<uint32_t> rendererPid{0};
    std::atomic<uint32_t> status{static_cast<uint32_t>(DisplayTimingStatus::Unavailable)};
    std::atomic<uint32_t> droppedTimestampCount{0};

    DisplayInputRetrievalSample inputSamples[DISPLAY_INPUT_RING_SIZE]{};
    alignas(64) std::atomic<uint64_t> inputWriteSequence{0};
    std::atomic<int64_t> refreshPeriodUs{0};
    DisplayTimingMilestones milestones[DISPLAY_TIMING_RING_SIZE]{};

    void Reset(uint32_t source, uint32_t renderer, DisplayTimingStatus newStatus) {
        publicationGeneration.fetch_add(1, std::memory_order_acq_rel);
        writeSequence.store(0, std::memory_order_relaxed);
        inputWriteSequence.store(0, std::memory_order_relaxed);
        refreshPeriodUs.store(0, std::memory_order_relaxed);
        lastPublishQpcUs.store(0, std::memory_order_relaxed);
        sourcePid.store(source, std::memory_order_relaxed);
        rendererPid.store(renderer, std::memory_order_relaxed);
        droppedTimestampCount.store(0, std::memory_order_relaxed);
        for (auto& sample : samples) {
            sample.sequence.store(0, std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_release);
            sample.screenTimeUs.store(0, std::memory_order_relaxed);
            sample.presentStartTimeUs.store(0, std::memory_order_relaxed);
            sample.flags.store(0, std::memory_order_relaxed);
            sample.graphTimeUs.store(0, std::memory_order_relaxed);
        }
        for (auto& milestone : milestones) {
            milestone.submitTimeUs.store(0, std::memory_order_relaxed);
            milestone.readyTimeUs.store(0, std::memory_order_relaxed);
            milestone.programmedTimeUs.store(0, std::memory_order_relaxed);
        }
        for (auto& sample : inputSamples) {
            sample.sequence.store(0, std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_release);
            sample.timeUs.store(0, std::memory_order_relaxed);
            sample.threadId.store(0, std::memory_order_relaxed);
        }
        status.store(static_cast<uint32_t>(newStatus), std::memory_order_relaxed);
        publicationGeneration.fetch_add(1, std::memory_order_release);
    }

    void SetStatus(DisplayTimingStatus newStatus) {
        status.store(static_cast<uint32_t>(newStatus), std::memory_order_release);
    }

    DisplayTimingStatus GetStatus() const {
        return static_cast<DisplayTimingStatus>(status.load(std::memory_order_acquire));
    }

    void Publish(int64_t screenTimeUs, int64_t publishQpcUs, int64_t presentStartTimeUs = 0,
                 bool screenTimeResolved = true, int64_t graphTimeUs = 0, bool composed = false,
                 const DisplayTimingMilestoneTimes& milestoneTimes = {}) {
        const bool refreshBounded = graphTimeUs > screenTimeUs;
        const uint32_t sampleFlags = (screenTimeResolved ? kDisplayTimingScreenTimeResolved : 0u) |
                                     (refreshBounded ? kDisplayTimingGraphTimeRefreshBounded : 0u) |
                                     (composed ? kDisplayTimingComposed : 0u);
        const uint64_t sequence = writeSequence.load(std::memory_order_relaxed) + 1;
        auto& sample = samples[(sequence - 1) & (DISPLAY_TIMING_RING_SIZE - 1)];
        auto& milestone = milestones[(sequence - 1) & (DISPLAY_TIMING_RING_SIZE - 1)];
        sample.sequence.store(0, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        sample.screenTimeUs.store(screenTimeUs, std::memory_order_relaxed);
        sample.presentStartTimeUs.store(presentStartTimeUs, std::memory_order_relaxed);
        sample.flags.store(sampleFlags, std::memory_order_relaxed);
        sample.graphTimeUs.store(refreshBounded ? graphTimeUs : screenTimeUs, std::memory_order_relaxed);
        milestone.submitTimeUs.store(milestoneTimes.submitTimeUs, std::memory_order_relaxed);
        milestone.readyTimeUs.store(milestoneTimes.readyTimeUs, std::memory_order_relaxed);
        milestone.programmedTimeUs.store(milestoneTimes.programmedTimeUs, std::memory_order_relaxed);
        sample.sequence.store(sequence, std::memory_order_release);
        lastPublishQpcUs.store(publishQpcUs, std::memory_order_relaxed);
        writeSequence.store(sequence, std::memory_order_release);
        status.store(static_cast<uint32_t>(DisplayTimingStatus::Active), std::memory_order_release);
    }

    void PublishInputRetrieval(int64_t timeUs, uint32_t threadId) {
        const uint64_t sequence = inputWriteSequence.load(std::memory_order_relaxed) + 1;
        auto& sample = inputSamples[(sequence - 1) & (DISPLAY_INPUT_RING_SIZE - 1)];
        sample.sequence.store(0, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        sample.timeUs.store(timeUs, std::memory_order_relaxed);
        sample.threadId.store(threadId, std::memory_order_relaxed);
        sample.sequence.store(sequence, std::memory_order_release);
        inputWriteSequence.store(sequence, std::memory_order_release);
    }

    bool ReadInputRetrieval(uint64_t sequence, int64_t& timeUs, uint32_t& threadId) const {
        if (sequence == 0)
            return false;
        const uint64_t generation = publicationGeneration.load(std::memory_order_acquire);
        if ((generation & 1u) != 0)
            return false;
        const auto& sample = inputSamples[(sequence - 1) & (DISPLAY_INPUT_RING_SIZE - 1)];
        if (sample.sequence.load(std::memory_order_acquire) != sequence)
            return false;
        timeUs = sample.timeUs.load(std::memory_order_relaxed);
        threadId = sample.threadId.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        return sample.sequence.load(std::memory_order_acquire) == sequence &&
               publicationGeneration.load(std::memory_order_acquire) == generation;
    }

    bool Read(uint64_t sequence, int64_t& screenTimeUs) const {
        int64_t unusedPresentStartTimeUs = 0;
        return Read(sequence, screenTimeUs, unusedPresentStartTimeUs);
    }

    bool Read(uint64_t sequence, int64_t& screenTimeUs, int64_t& presentStartTimeUs) const {
        bool unusedScreenTimeResolved = false;
        return Read(sequence, screenTimeUs, presentStartTimeUs, unusedScreenTimeResolved);
    }

    bool Read(uint64_t sequence, int64_t& screenTimeUs, int64_t& presentStartTimeUs,
              bool& screenTimeResolved) const {
        int64_t unusedGraphTimeUs = 0;
        return Read(sequence, screenTimeUs, presentStartTimeUs, screenTimeResolved, unusedGraphTimeUs);
    }

    bool Read(uint64_t sequence, int64_t& screenTimeUs, int64_t& presentStartTimeUs,
              bool& screenTimeResolved, int64_t& graphTimeUs) const {
        bool unusedComposed = false;
        return Read(sequence, screenTimeUs, presentStartTimeUs, screenTimeResolved, graphTimeUs, unusedComposed);
    }

    bool Read(uint64_t sequence, int64_t& screenTimeUs, int64_t& presentStartTimeUs,
              bool& screenTimeResolved, int64_t& graphTimeUs, bool& composed) const {
        if (sequence == 0)
            return false;
        const uint64_t generation = publicationGeneration.load(std::memory_order_acquire);
        if ((generation & 1u) != 0)
            return false;
        const auto& sample = samples[(sequence - 1) & (DISPLAY_TIMING_RING_SIZE - 1)];
        if (sample.sequence.load(std::memory_order_acquire) != sequence)
            return false;
        screenTimeUs = sample.screenTimeUs.load(std::memory_order_relaxed);
        presentStartTimeUs = sample.presentStartTimeUs.load(std::memory_order_relaxed);
        const uint32_t sampleFlags = sample.flags.load(std::memory_order_relaxed);
        screenTimeResolved = (sampleFlags & kDisplayTimingScreenTimeResolved) != 0;
        composed = (sampleFlags & kDisplayTimingComposed) != 0;
        graphTimeUs = sample.graphTimeUs.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        return sample.sequence.load(std::memory_order_acquire) == sequence &&
               publicationGeneration.load(std::memory_order_acquire) == generation;
    }

    bool ReadFlip(uint64_t sequence, DisplayTimingFlipRecord& record) const {
        if (sequence == 0)
            return false;
        const uint64_t generation = publicationGeneration.load(std::memory_order_acquire);
        if ((generation & 1u) != 0)
            return false;
        const std::size_t index = (sequence - 1) & (DISPLAY_TIMING_RING_SIZE - 1);
        const auto& sample = samples[index];
        const auto& milestone = milestones[index];
        if (sample.sequence.load(std::memory_order_acquire) != sequence)
            return false;
        record.screenTimeUs = sample.screenTimeUs.load(std::memory_order_relaxed);
        record.presentStartTimeUs = sample.presentStartTimeUs.load(std::memory_order_relaxed);
        record.composed = (sample.flags.load(std::memory_order_relaxed) & kDisplayTimingComposed) != 0;
        record.milestones.submitTimeUs = milestone.submitTimeUs.load(std::memory_order_relaxed);
        record.milestones.readyTimeUs = milestone.readyTimeUs.load(std::memory_order_relaxed);
        record.milestones.programmedTimeUs = milestone.programmedTimeUs.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        return sample.sequence.load(std::memory_order_acquire) == sequence &&
               publicationGeneration.load(std::memory_order_acquire) == generation;
    }
};

#pragma pack(pop)

static_assert((DISPLAY_TIMING_RING_SIZE & (DISPLAY_TIMING_RING_SIZE - 1)) == 0,
              "Display timing ring size must be a power of two");
static_assert((DISPLAY_INPUT_RING_SIZE & (DISPLAY_INPUT_RING_SIZE - 1)) == 0,
              "Display input ring size must be a power of two");
