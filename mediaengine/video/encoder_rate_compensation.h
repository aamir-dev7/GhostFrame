#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ce::media {

class SubmittedRateCompensation {
public:
    static constexpr double kPeakAllowance = 1.10;
    static constexpr double kLiveMinFactor = 0.5;

    struct Rates {
        int64_t bitRate = 0;
        int64_t maxRate = 0;
        double factor = 1.0;
    };

    void Reset(int fps, int64_t baseBitRate, int64_t baseMaxRate, bool liveCap);
    bool Active() const {
        return active_;
    }

    void ObserveSlot(bool submitted);
    bool TakeChange();
    Rates Current() const {
        return current_;
    }

    void OnRejected();

    double MaxAppliedFactor() const {
        return maxAppliedFactor_;
    }
    uint64_t Changes() const {
        return changes_;
    }
    uint64_t PeakCapped() const {
        return peakCapped_;
    }
    uint64_t Rejections() const {
        return rejections_;
    }
    size_t ShortWindow() const {
        return shortWindow_.size();
    }

private:
    class Window {
    public:
        void Reset(size_t slots, double fill);
        double Push(double value);
        double Sum() const {
            return sum_;
        }
        double Fraction() const {
            return sum_ / static_cast<double>(values_.size());
        }
        double Oldest() const {
            return values_[next_];
        }
        size_t size() const {
            return values_.size();
        }

    private:
        std::vector<double> values_;
        size_t next_ = 0;
        double sum_ = 0.0;
    };

    void UpdateDesired();
    void Apply(double factor);
    Rates RatesFor(double factor) const;

    bool active_ = false;
    bool liveCap_ = false;
    int64_t baseBitRate_ = 0;
    int64_t baseMaxRate_ = 0;
    double factorCap_ = 1.0;
    Window longWindow_;
    Window shortWindow_;
    Window spend_;
    double desired_ = 1.0;
    Rates current_;
    double maxAppliedFactor_ = 1.0;
    size_t slotsSinceChange_ = 0;
    bool pending_ = false;
    uint64_t changes_ = 0;
    uint64_t peakCapped_ = 0;
    uint64_t rejections_ = 0;
};

}
