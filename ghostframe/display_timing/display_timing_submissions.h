#pragma once

#include <dxgi.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <unordered_map>

#include "display_timing_correlation.h"
#include "display_timing_policy.h"

class DisplaySubmissionTracker {
public:
    static constexpr std::size_t kMaxPendingPresentsPerProcess = 16;

    bool ObserveRuntimePresent(uint32_t processId, uint32_t threadId, int64_t timestamp,
                               int32_t syncInterval = kUnknownSyncInterval, uint32_t presentFlags = 0) {
        if ((presentFlags & DXGI_PRESENT_TEST) != 0) {
            ++ignoredTestPresents_;
            return false;
        }
        auto& pending = pendingPresents_[processId];
        if (pending.size() >= kMaxPendingPresentsPerProcess)
            pending.pop_front();
        pending.push_back({threadId, timestamp, syncInterval});
        ++observedPresents_;
        return true;
    }

    bool Associate(uint32_t processId, uint32_t threadId, uint32_t submitSequence, int64_t timestamp,
                   bool* outIsFallback = nullptr) {
        if (outIsFallback)
            *outIsFallback = false;
        const auto process = pendingPresents_.find(processId);
        if (process != pendingPresents_.end() && !process->second.empty()) {
            auto& pending = process->second;
            std::array<uint32_t, kMaxPendingPresentsPerProcess> pendingThreadIds = {};
            const std::size_t pendingCount = std::min(pending.size(), pendingThreadIds.size());
            for (std::size_t i = 0; i < pendingCount; ++i)
                pendingThreadIds[i] = pending[i].threadId;
            const std::size_t selected =
                SelectDisplaySubmissionPresent(pendingThreadIds.data(), pendingCount, threadId);
            if (selected != kNoPendingDisplayPresent) {
                associations_[submitSequence].push_back({processId, timestamp, nextAssociationId_++,
                                                         pending[selected].timestamp, pending[selected].syncInterval});
                pending.erase(pending.begin() +
                              static_cast<std::deque<PendingRuntimePresent>::difference_type>(selected));
                if (pending.empty())
                    pendingPresents_.erase(process);
                ++observedAssociations_;
                return true;
            }
        }
        associations_[submitSequence].push_back(
            {processId, timestamp, nextAssociationId_++, timestamp});
        if (outIsFallback)
            *outIsFallback = true;
        ++observedAssociations_;
        ++observedFallbackAssociations_;
        return true;
    }

    void SetMaxCompletionAge(int64_t maxAge) noexcept {
        maxCompletionAge_ = maxAge;
    }

    const SubmitAssociation* Find(uint32_t submitSequence) const {
        const auto association = associations_.find(submitSequence);
        if (association != associations_.end() && !association->second.empty())
            return &association->second.front();
        return nullptr;
    }

    const SubmitAssociation* FindForCompletion(uint32_t submitSequence, int64_t completionTimestamp) {
        const auto found = associations_.find(submitSequence);
        if (found == associations_.end())
            return nullptr;
        auto& queue = found->second;
        while (!queue.empty() && completionTimestamp >= queue.front().timestamp &&
               !IsPlausibleSubmitCompletion(queue.front().timestamp, completionTimestamp, maxCompletionAge_)) {
            queue.pop_front();
            ++rejectedStaleCompletions_;
        }
        if (queue.empty()) {
            associations_.erase(found);
            return nullptr;
        }
        if (!IsPlausibleSubmitCompletion(queue.front().timestamp, completionTimestamp, maxCompletionAge_))
            return nullptr;
        ++matchedCompletions_;
        return &queue.front();
    }

    void MarkReady(uint32_t submitSequence, int64_t timestamp) {
        if (SubmitAssociation* association = PendingFor(submitSequence, timestamp);
            association && association->readyTimestamp == 0) {
            association->readyTimestamp = timestamp;
            ++readyMarks_;
        }
    }

    void MarkProgrammed(uint32_t submitSequence, int64_t timestamp) {
        if (SubmitAssociation* association = PendingFor(submitSequence, timestamp);
            association && association->programmedTimestamp == 0) {
            association->programmedTimestamp = timestamp;
            ++programmedMarks_;
        }
    }

    bool HasAssociations() const noexcept { return !associations_.empty(); }

    bool EraseAssociation(uint32_t submitSequence, uint64_t associationId) {
        const auto found = associations_.find(submitSequence);
        if (found == associations_.end())
            return false;
        auto& queue = found->second;
        for (auto it = queue.begin(); it != queue.end(); ++it) {
            if (it->associationId != associationId)
                continue;
            queue.erase(it);
            if (queue.empty())
                associations_.erase(found);
            return true;
        }
        return false;
    }

    void EraseProcess(uint32_t processId) {
        for (auto it = associations_.begin(); it != associations_.end();) {
            auto& queue = it->second;
            for (auto entry = queue.begin(); entry != queue.end();)
                entry = entry->processId == processId ? queue.erase(entry) : std::next(entry);
            it = queue.empty() ? associations_.erase(it) : std::next(it);
        }
    }

    void Erase(uint32_t submitSequence) {
        const auto association = associations_.find(submitSequence);
        if (association == associations_.end())
            return;
        association->second.pop_front();
        if (association->second.empty())
            associations_.erase(association);
    }

    std::size_t PruneBefore(int64_t cutoff) {
        for (auto it = pendingPresents_.begin(); it != pendingPresents_.end();) {
            auto& presents = it->second;
            while (!presents.empty() && presents.front().timestamp < cutoff)
                presents.pop_front();
            it = presents.empty() ? pendingPresents_.erase(it) : std::next(it);
        }
        std::size_t expired = 0;
        for (auto it = associations_.begin(); it != associations_.end();) {
            auto& associations = it->second;
            while (!associations.empty() && associations.front().timestamp < cutoff) {
                lastExpiredProcessId_ = associations.front().processId;
                associations.pop_front();
                ++expired;
            }
            it = associations.empty() ? associations_.erase(it) : std::next(it);
        }
        expiredAssociations_ += expired;
        return expired;
    }

    void Clear() {
        pendingPresents_.clear();
        associations_.clear();
    }

    uint64_t observedPresents() const noexcept { return observedPresents_; }
    uint64_t ignoredTestPresents() const noexcept { return ignoredTestPresents_; }
    uint64_t observedAssociations() const noexcept { return observedAssociations_; }
    uint64_t observedFallbackAssociations() const noexcept { return observedFallbackAssociations_; }
    uint64_t matchedCompletions() const noexcept { return matchedCompletions_; }
    uint64_t rejectedStaleCompletions() const noexcept { return rejectedStaleCompletions_; }
    uint64_t expiredAssociations() const noexcept { return expiredAssociations_; }
    uint32_t lastExpiredProcessId() const noexcept { return lastExpiredProcessId_; }
    uint64_t readyMarks() const noexcept { return readyMarks_; }
    uint64_t programmedMarks() const noexcept { return programmedMarks_; }

private:
    SubmitAssociation* PendingFor(uint32_t submitSequence, int64_t timestamp) {
        const auto found = associations_.find(submitSequence);
        if (found == associations_.end() || found->second.empty())
            return nullptr;
        SubmitAssociation& association = found->second.front();
        if (timestamp < association.timestamp ||
            !IsPlausibleSubmitCompletion(association.timestamp, timestamp, maxCompletionAge_))
            return nullptr;
        return &association;
    }

    std::unordered_map<uint32_t, std::deque<PendingRuntimePresent>> pendingPresents_;
    std::unordered_map<uint32_t, std::deque<SubmitAssociation>> associations_;
    int64_t maxCompletionAge_ = 0;
    uint64_t nextAssociationId_ = 1;
    uint64_t observedPresents_ = 0;
    uint64_t ignoredTestPresents_ = 0;
    uint64_t observedAssociations_ = 0;
    uint64_t observedFallbackAssociations_ = 0;
    uint64_t matchedCompletions_ = 0;
    uint64_t rejectedStaleCompletions_ = 0;
    uint64_t expiredAssociations_ = 0;
    uint32_t lastExpiredProcessId_ = 0;
    uint64_t readyMarks_ = 0;
    uint64_t programmedMarks_ = 0;
};

class DisplaySubmissionExpiryMonitor {
public:
    enum class Transition : uint8_t {
        None,
        Started,
        Stopped,
        StopRefused,
    };

    Transition Observe(uint64_t expired, uint64_t matchedTotal, uint64_t composedClaimedTotal, uint64_t nowMs) {
        episodeDurationMs_ = expiring_ && nowMs >= lastTransitionMs_ ? nowMs - lastTransitionMs_ : 0;
        const uint64_t completed = matchedTotal - matchedAtLastObserve_;
        const uint64_t composedClaimed = composedClaimedTotal - composedClaimedAtLastObserve_;
        matchedAtLastObserve_ = matchedTotal;
        composedClaimedAtLastObserve_ = composedClaimedTotal;
        lastCompleted_ = completed;
        lastComposedClaimed_ = composedClaimed;
        if (!expiring_)
            return expired != 0 && completed == 0 ? Change(true, nowMs) : Transition::None;
        if (completed == 0)
            return Transition::None;
        if (composedClaimed != 0) {
            ++refusedStops_;
            if (stopRefusedReported_)
                return Transition::None;
            stopRefusedReported_ = true;
            return Transition::StopRefused;
        }
        return Change(false, nowMs);
    }

    bool expiring() const noexcept { return expiring_; }
    uint64_t lastCompleted() const noexcept { return lastCompleted_; }
    uint64_t lastComposedClaimed() const noexcept { return lastComposedClaimed_; }
    uint64_t refusedStops() const noexcept { return refusedStops_; }
    uint64_t episodeDurationMs() const noexcept { return episodeDurationMs_; }

private:
    Transition Change(bool expiring, uint64_t nowMs) {
        expiring_ = expiring;
        lastTransitionMs_ = nowMs;
        if (expiring) {
            refusedStops_ = 0;
            stopRefusedReported_ = false;
        }
        return expiring ? Transition::Started : Transition::Stopped;
    }

    bool expiring_ = false;
    bool stopRefusedReported_ = false;
    uint64_t lastTransitionMs_ = 0;
    uint64_t episodeDurationMs_ = 0;
    uint64_t matchedAtLastObserve_ = 0;
    uint64_t composedClaimedAtLastObserve_ = 0;
    uint64_t lastCompleted_ = 0;
    uint64_t lastComposedClaimed_ = 0;
    uint64_t refusedStops_ = 0;
};
