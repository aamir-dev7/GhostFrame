#pragma once

#include <atomic>
#include <functional>
#include <optional>
#include <thread>
#include <utility>

namespace ce::startup {

class SetupWorker {
public:
    SetupWorker() = default;
    SetupWorker(const SetupWorker&) = delete;
    SetupWorker& operator=(const SetupWorker&) = delete;
    ~SetupWorker() {
        Shutdown();
    }

    bool Start(std::function<unsigned long()> work) {
        if (Busy())
            return false;
        if (thread_.joinable())
            thread_.join();
        busy_.store(true, std::memory_order_release);
        complete_.store(false, std::memory_order_release);
        try {
            thread_ = std::thread([this, work = std::move(work)] {
                unsigned long result = kNotEnoughMemory;
                try {
                    result = work();
                } catch (...) {
                    result = kNotEnoughMemory;
                }
                result_.store(result, std::memory_order_relaxed);
                complete_.store(true, std::memory_order_release);
            });
        } catch (...) {
            result_.store(kNotEnoughMemory, std::memory_order_relaxed);
            complete_.store(true, std::memory_order_release);
        }
        return true;
    }

    bool Busy() const {
        return busy_.load(std::memory_order_acquire);
    }

    std::optional<unsigned long> TakeResult() {
        if (!complete_.exchange(false, std::memory_order_acq_rel))
            return std::nullopt;
        return Finish();
    }

    std::optional<unsigned long> WaitForResult() {
        if (!Busy())
            return std::nullopt;
        if (thread_.joinable())
            thread_.join();
        complete_.store(false, std::memory_order_release);
        return Finish();
    }

    void Shutdown() {
        if (thread_.joinable())
            thread_.join();
        complete_.store(false);
        busy_.store(false);
    }

private:
    static constexpr unsigned long kNotEnoughMemory = 8;

    unsigned long Finish() {
        if (thread_.joinable())
            thread_.join();
        busy_.store(false, std::memory_order_release);
        return result_.load(std::memory_order_relaxed);
    }

    std::atomic<bool> busy_{false};
    std::atomic<bool> complete_{false};
    std::atomic<unsigned long> result_{0};
    std::thread thread_;
};

}
