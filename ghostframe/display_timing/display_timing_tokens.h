#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace display_timing_tokens {

inline constexpr uint32_t kStateCompleted = 2;
inline constexpr uint32_t kStateInFrame = 3;
inline constexpr uint32_t kStateConfirmed = 4;
inline constexpr uint32_t kStateRetired = 5;
inline constexpr uint32_t kStateDiscarded = 6;

struct TokenCounts {
    uint64_t confirmed = 0;
    uint64_t retired = 0;
    uint64_t flipped = 0;
    uint64_t discarded = 0;

    bool operator==(const TokenCounts& other) const noexcept {
        return confirmed == other.confirmed && retired == other.retired && flipped == other.flipped &&
               discarded == other.discarded;
    }
};

struct SurfaceOnset {
    uint32_t processId = 0;
    uint64_t surfaceLuid = 0;
    uint64_t bindId = 0;
    int64_t firstPresentUs = 0;
    int64_t shownUs = 0;
    bool shownByIndependentFlip = false;
    uint64_t presents = 0;
    uint64_t discardedBefore = 0;
};

class CompositionTokenTally {
public:
    static constexpr std::size_t kMaxTracked = 256;
    static constexpr std::size_t kRememberedSurfaces = 8;
    static constexpr std::size_t kMaxOnsets = 4;

    void ObserveCreated(uint32_t processId, uint64_t surfaceLuid, uint64_t presentCount, uint64_t bindId,
                        int64_t timeUs) {
        if (tokens_.size() >= kMaxTracked) {
            tokens_.erase(tokens_.begin());
            ++evicted_;
        }
        tokens_.push_back({surfaceLuid, static_cast<uint32_t>(presentCount), bindId, false});
        ++created_;
        NoteOnsetPresent(processId, surfaceLuid, bindId, timeUs);
    }

    enum class Match : uint8_t {
        kUnmatched,
        kCounted,
        kIgnored,
    };

    Match ObserveState(uint64_t surfaceLuid, uint32_t presentCount, uint64_t bindId, uint32_t newState,
                       bool independentFlip, int64_t timeUs) {
        std::size_t found = tokens_.size();
        for (std::size_t i = tokens_.size(); i-- > 0;) {
            if (tokens_[i].surfaceLuid == surfaceLuid && tokens_[i].presentCount == presentCount &&
                tokens_[i].bindId == bindId) {
                found = i;
                break;
            }
        }
        if (found == tokens_.size()) {
            ++unmatched_;
            return Match::kUnmatched;
        }
        Token& token = tokens_[found];
        switch (newState) {
            case kStateConfirmed:
                Count(&TokenCounts::confirmed);
                return Match::kCounted;
            case kStateRetired:
                token.retired = true;
                Count(&TokenCounts::retired);
                NoteOnsetShown(surfaceLuid, bindId, timeUs, false);
                return Match::kCounted;
            case kStateDiscarded: {
                const bool wasRetired = token.retired;
                tokens_.erase(tokens_.begin() + static_cast<std::ptrdiff_t>(found));
                if (wasRetired)
                    return Match::kIgnored;
                if (independentFlip) {
                    Count(&TokenCounts::flipped);
                    NoteOnsetShown(surfaceLuid, bindId, timeUs, true);
                } else {
                    Count(&TokenCounts::discarded);
                    NoteOnsetDiscarded(surfaceLuid, bindId);
                }
                return Match::kCounted;
            }
            default:
                return Match::kIgnored;
        }
    }

    std::optional<SurfaceOnset> TakeOnset() {
        if (finished_.empty())
            return std::nullopt;
        SurfaceOnset onset = finished_.front();
        finished_.pop_front();
        return onset;
    }

    void BeginEpisode() { episode_ = {}; }

    bool HasTrackedTokens() const noexcept { return !tokens_.empty(); }
    std::size_t tracked() const noexcept { return tokens_.size(); }
    const TokenCounts& total() const noexcept { return total_; }
    const TokenCounts& episode() const noexcept { return episode_; }
    uint64_t created() const noexcept { return created_; }
    uint64_t unmatched() const noexcept { return unmatched_; }
    uint64_t evicted() const noexcept { return evicted_; }
    uint64_t onsetsDropped() const noexcept { return onsetsDropped_; }

private:
    struct Token {
        uint64_t surfaceLuid = 0;
        uint32_t presentCount = 0;
        uint64_t bindId = 0;
        bool retired = false;
    };

    struct SurfaceKey {
        uint32_t processId = 0;
        uint64_t surfaceLuid = 0;
        uint64_t bindId = 0;
    };

    void Count(uint64_t TokenCounts::* field) {
        ++(total_.*field);
        ++(episode_.*field);
    }

    void NoteOnsetPresent(uint32_t processId, uint64_t surfaceLuid, uint64_t bindId, int64_t timeUs) {
        for (SurfaceOnset& onset : pending_) {
            if (onset.surfaceLuid == surfaceLuid && onset.bindId == bindId) {
                ++onset.presents;
                return;
            }
        }
        for (const SurfaceKey& known : known_) {
            if (known.processId == processId && known.surfaceLuid == surfaceLuid && known.bindId == bindId)
                return;
        }
        for (std::size_t i = 0; i < pending_.size();) {
            if (pending_[i].processId == processId) {
                Finish(i);
            } else {
                ++i;
            }
        }
        if (pending_.size() >= kMaxOnsets)
            Finish(0);
        if (known_.size() >= kRememberedSurfaces)
            known_.erase(known_.begin());
        known_.push_back({processId, surfaceLuid, bindId});
        SurfaceOnset onset;
        onset.processId = processId;
        onset.surfaceLuid = surfaceLuid;
        onset.bindId = bindId;
        onset.firstPresentUs = timeUs;
        onset.presents = 1;
        pending_.push_back(onset);
    }

    void NoteOnsetShown(uint64_t surfaceLuid, uint64_t bindId, int64_t timeUs, bool byIndependentFlip) {
        for (std::size_t i = 0; i < pending_.size(); ++i) {
            if (pending_[i].surfaceLuid == surfaceLuid && pending_[i].bindId == bindId) {
                pending_[i].shownUs = timeUs;
                pending_[i].shownByIndependentFlip = byIndependentFlip;
                Finish(i);
                return;
            }
        }
    }

    void NoteOnsetDiscarded(uint64_t surfaceLuid, uint64_t bindId) {
        for (SurfaceOnset& onset : pending_) {
            if (onset.surfaceLuid == surfaceLuid && onset.bindId == bindId) {
                ++onset.discardedBefore;
                return;
            }
        }
    }

    void Finish(std::size_t index) {
        if (finished_.size() >= kMaxOnsets) {
            finished_.pop_front();
            ++onsetsDropped_;
        }
        finished_.push_back(pending_[index]);
        pending_.erase(pending_.begin() + static_cast<std::ptrdiff_t>(index));
    }

    std::vector<Token> tokens_;
    std::vector<SurfaceKey> known_;
    std::vector<SurfaceOnset> pending_;
    std::deque<SurfaceOnset> finished_;
    TokenCounts total_;
    TokenCounts episode_;
    uint64_t created_ = 0;
    uint64_t unmatched_ = 0;
    uint64_t evicted_ = 0;
    uint64_t onsetsDropped_ = 0;
};

}
