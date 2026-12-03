#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace display_stall_trace {

inline constexpr int64_t kMinimumSilenceUs = 1'000'000;
inline constexpr int64_t kOngoingSealUs = 10'000'000;
inline constexpr uint32_t kMinimumPresents = 8;
inline constexpr int64_t kMaximumPresentGapUs = 500'000;
inline constexpr uint32_t kMaximumSealsPerSession = 6;
inline constexpr uint32_t kMaximumSwitchSealsPerSession = 2;
inline constexpr std::size_t kMaximumProcesses = 4;
// Swapchains a process presented on recently: presenting on one of them again is no switch (a game alternating two
// chains, or an overlay's own chain).
inline constexpr std::size_t kRememberedSwapchains = 4;

enum class SealReason : uint8_t { kNone, kOngoing, kEnded, kSwitch };

inline const char* SealReasonName(SealReason reason) {
    switch (reason) {
        case SealReason::kOngoing:
            return "ongoing";
        case SealReason::kEnded:
            return "ended";
        case SealReason::kSwitch:
            return "switch";
        case SealReason::kNone:
        default:
            return "none";
    }
}

struct SealRequest {
    SealReason reason = SealReason::kNone;
    uint32_t episode = 0;
    uint32_t processId = 0;
    uint64_t silenceMs = 0;
    int64_t silenceStartUs = 0;
    uint32_t presents = 0;
    explicit operator bool() const noexcept { return reason != SealReason::kNone; }
};

class Policy {
public:
    void OnPresent(uint32_t processId, int64_t us, uint64_t swapchain = 0) {
        Process* process = Find(processId, true);
        if (!process)
            return;
        process->lastSeenUs = us;
        process->NoteSwapchain(swapchain, us);
        if (process->lastChangeUs == 0 || us <= process->lastChangeUs)
            return;
        if (process->firstUs == 0 || us - process->lastPresentUs > kMaximumPresentGapUs)
            process->StartSilence(us);
        process->lastPresentUs = us;
        ++process->presents;
    }

    void OnScreenChange(uint32_t processId, int64_t us) {
        Process* process = Find(processId, true);
        if (!process)
            return;
        if (us > process->lastSeenUs)
            process->lastSeenUs = us;
        if (process->firstUs != 0 && us > process->firstUs) {
            const int64_t silenceUs = us - process->firstUs;
            if (process->Qualifies(silenceUs) && !pending_)
                pending_ = Take(*process, SealReason::kEnded, silenceUs);
            process->firstUs = 0;
        }
        if (process->switchFirstUs != 0 && us > process->switchFirstUs) {
            const int64_t switchUs = us - process->switchFirstUs;
            if (!process->background && switchUs < kMinimumSilenceUs && !pending_)
                pending_ = TakeSwitch(*process, switchUs);
            process->switchFirstUs = 0;
        }
        if (us > process->lastChangeUs)
            process->lastChangeUs = us;
    }

    SealRequest Observe(int64_t nowUs, uint32_t foregroundProcessId) {
        for (Process& process : processes_) {
            if (process.processId != 0 && process.processId != foregroundProcessId)
                process.background = true;
        }
        if (pending_) {
            const SealRequest request = pending_;
            pending_ = {};
            return request;
        }
        Process* process = Find(foregroundProcessId, false);
        if (!process || process->firstUs == 0 || process->ongoingSealed)
            return {};
        const int64_t silenceUs = nowUs - process->firstUs;
        if (silenceUs < kOngoingSealUs || nowUs - process->lastPresentUs > kMaximumPresentGapUs ||
            !process->Qualifies(silenceUs))
            return {};
        process->ongoingSealed = true;
        return Take(*process, SealReason::kOngoing, silenceUs);
    }

    uint32_t seals() const noexcept { return seals_; }
    uint32_t switchSeals() const noexcept { return switchSeals_; }
    uint32_t refusedForLimit() const noexcept { return refusedForLimit_; }

private:
    struct Process {
        uint32_t processId = 0;
        int64_t lastChangeUs = 0;
        int64_t firstUs = 0;
        int64_t lastPresentUs = 0;
        int64_t lastSeenUs = 0;
        uint32_t presents = 0;
        uint32_t episode = 0;
        bool background = false;
        bool ongoingSealed = false;
        std::array<uint64_t, kRememberedSwapchains> swapchains{};
        int64_t switchFirstUs = 0;
        uint32_t switchPresents = 0;

        void NoteSwapchain(uint64_t swapchain, int64_t us) {
            if (swapchain == 0)
                return;
            if (swapchain != swapchains[0]) {
                const auto known = std::find(swapchains.begin(), swapchains.end(), swapchain);
                if (known == swapchains.end() && swapchains[0] != 0 && lastChangeUs != 0) {
                    switchFirstUs = us;
                    switchPresents = 0;
                }
                std::rotate(swapchains.begin(), known == swapchains.end() ? swapchains.end() - 1 : known,
                            known == swapchains.end() ? swapchains.end() : known + 1);
                swapchains[0] = swapchain;
            }
            if (switchFirstUs != 0)
                ++switchPresents;
        }

        void StartSilence(int64_t us) {
            firstUs = us;
            presents = 0;
            episode = 0;
            background = false;
            ongoingSealed = false;
        }
        bool Qualifies(int64_t silenceUs) const {
            return !background && silenceUs >= kMinimumSilenceUs && presents >= kMinimumPresents;
        }
    };

    Process* Find(uint32_t processId, bool create) {
        if (processId == 0)
            return nullptr;
        Process* oldest = &processes_[0];
        for (Process& process : processes_) {
            if (process.processId == processId)
                return &process;
            if (oldest->processId != 0 && (process.processId == 0 || process.lastSeenUs < oldest->lastSeenUs))
                oldest = &process;
        }
        if (!create)
            return nullptr;
        *oldest = Process{};
        oldest->processId = processId;
        return oldest;
    }

    SealRequest Take(Process& process, SealReason reason, int64_t silenceUs) {
        if (process.episode == 0)
            process.episode = ++episodes_;
        if (seals_ >= kMaximumSealsPerSession) {
            ++refusedForLimit_;
            return {};
        }
        ++seals_;
        return {reason,          process.episode, process.processId, static_cast<uint64_t>(silenceUs / 1000),
                process.firstUs, process.presents};
    }

    SealRequest TakeSwitch(const Process& process, int64_t switchUs) {
        if (switchSeals_ >= kMaximumSwitchSealsPerSession) {
            ++refusedForLimit_;
            return {};
        }
        ++switchSeals_;
        return {SealReason::kSwitch,   ++episodes_, process.processId, static_cast<uint64_t>(switchUs / 1000),
                process.switchFirstUs, process.switchPresents};
    }

    std::array<Process, kMaximumProcesses> processes_{};
    SealRequest pending_;
    uint32_t episodes_ = 0;
    uint32_t seals_ = 0;
    uint32_t switchSeals_ = 0;
    uint32_t refusedForLimit_ = 0;
};

}
