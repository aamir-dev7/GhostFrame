#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>

class DuplicationFirstFrameGate {
public:
    void Reset() {
        std::lock_guard<std::mutex> lock(mutex_);
        proof_ = Proof::Pending;
        failureReason_.clear();
        deliveryOpen_ = false;
        closed_ = false;
    }

    void Prove() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (proof_ == Proof::Pending)
                proof_ = Proof::Valid;
        }
        cv_.notify_all();
    }

    void Fail(const std::string& reason) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (proof_ != Proof::Pending)
                return;
            proof_ = Proof::Invalid;
            failureReason_ = reason;
        }
        cv_.notify_all();
    }

    bool WaitForProof(std::chrono::milliseconds timeout) {
        std::unique_lock<std::mutex> lock(mutex_);
        const bool decided = cv_.wait_for(lock, timeout, [&] { return proof_ != Proof::Pending || closed_; });
        if (proof_ == Proof::Valid && !closed_)
            return true;
        if (failureReason_.empty()) {
            failureReason_ = !decided ? "timed out waiting for first duplication frame format proof"
                                      : "capture thread stopped";
        }
        return false;
    }

    void OpenDelivery() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            deliveryOpen_ = true;
        }
        cv_.notify_all();
    }

    bool WaitForDelivery() {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [&] { return deliveryOpen_ || closed_; });
        return deliveryOpen_ && !closed_;
    }

    void Close() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closed_ = true;
        }
        cv_.notify_all();
    }

    std::string FailureReason() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return failureReason_;
    }

private:
    enum class Proof : uint8_t { Pending, Valid, Invalid };
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    Proof proof_ = Proof::Pending;
    std::string failureReason_;
    bool deliveryOpen_ = false;
    bool closed_ = false;
};
