#pragma once

#include "include/ghostframe/ghostframe.h"

#include <atomic>
#include <cstdint>
#include <mutex>

namespace ce::capi {

void LogUnknownHandle(const char* entryPoint, uint64_t failedLookups);

template <class T>
class HandleRegistry {
public:
    enum class State { Empty, Claiming, Live };

    class [[nodiscard]] Claim {
    public:
        Claim(const Claim&) = delete;
        Claim& operator=(const Claim&) = delete;
        Claim(Claim&& other) noexcept : registry_(other.registry_), status_(other.status_) {
            other.registry_ = nullptr;
        }
        ~Claim() {
            if (registry_)
                registry_->Abandon();
        }
        explicit operator bool() const noexcept {
            return status_ == CE_OK;
        }
        ce_status_t status() const noexcept {
            return status_;
        }
        bool Publish(T* object) noexcept {
            if (!registry_)
                return false;
            HandleRegistry* registry = registry_;
            registry_ = nullptr;
            return registry->PublishClaimed(object);
        }

    private:
        friend class HandleRegistry;
        Claim(HandleRegistry* registry, ce_status_t status) noexcept
            : registry_(status == CE_OK ? registry : nullptr),
              status_(status) {}
        HandleRegistry* registry_;
        ce_status_t status_;
    };

    HandleRegistry() = default;
    HandleRegistry(const HandleRegistry&) = delete;
    HandleRegistry& operator=(const HandleRegistry&) = delete;

    Claim TryClaim() noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ != State::Empty)
            return Claim(this, CE_E_BUSY);
        state_ = State::Claiming;
        return Claim(this, CE_OK);
    }

    T* Find(const T* handle) noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ == State::Live && handle != nullptr && handle == live_)
            return live_;
        misses_.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }

    ce_status_t Retire(const T* handle) noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ != State::Live || handle == nullptr || handle != live_) {
            misses_.fetch_add(1, std::memory_order_relaxed);
            return CE_E_INVALID_ARGUMENT;
        }
        live_ = nullptr;
        state_ = State::Empty;
        return CE_OK;
    }

    State GetState() const noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        return state_;
    }
    uint64_t Generation() const noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        return generation_;
    }
    uint64_t Misses() const noexcept {
        return misses_.load(std::memory_order_relaxed);
    }

private:
    bool PublishClaimed(T* object) noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ != State::Claiming)
            return false;
        if (object == nullptr) {
            state_ = State::Empty;
            return false;
        }
        live_ = object;
        state_ = State::Live;
        ++generation_;
        return true;
    }
    void Abandon() noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ == State::Claiming)
            state_ = State::Empty;
    }

    mutable std::mutex mutex_;
    State state_ = State::Empty;
    T* live_ = nullptr;
    uint64_t generation_ = 0;
    std::atomic<uint64_t> misses_{0};
};

inline HandleRegistry<ce_runtime>& LiveRuntimes() noexcept {
    static HandleRegistry<ce_runtime> registry;
    return registry;
}

inline ce_runtime* ResolveRuntime(const ce_runtime* handle, const char* entryPoint) noexcept {
    ce_runtime* runtime = LiveRuntimes().Find(handle);
    if (!runtime)
        LogUnknownHandle(entryPoint, LiveRuntimes().Misses());
    return runtime;
}

}
