#pragma once

#include <algorithm>
#include <atomic>
#include <exception>
#include <functional>
#include <mutex>
#include <vector>

class AudioRingBuffer {
public:
    AudioRingBuffer(size_t capacitySamples)
        : capacity(capacitySamples),
          readPos(0),
          writePos(0),
          available(0),
          droppedSamples(0) {
        buffer.resize(capacitySamples, 0.0f);
    }

    size_t Write(const float* data, size_t count);

    size_t WriteRetainNew(const float* data, size_t count);

    size_t Read(float* outData, size_t count);

    size_t Peek(float* outData, size_t count);

    size_t Skip(size_t count);

    void Clear();

    size_t GetAvailable() const {
        return available.load(std::memory_order_acquire);
    }

    size_t GetFree() const {
        const size_t currentCapacity = capacity.load(std::memory_order_acquire);
        const size_t currentAvailable = available.load(std::memory_order_acquire);
        return currentAvailable < currentCapacity ? currentCapacity - currentAvailable : 0;
    }

    size_t GetCapacity() const {
        return capacity.load(std::memory_order_acquire);
    }

    bool EnsureCapacity(size_t newCapacitySamples) {
        std::lock_guard<std::mutex> lock(mutex);
        const size_t currentCapacity = capacity.load(std::memory_order_relaxed);
        if (newCapacitySamples <= currentCapacity) {
            return true;
        }
        if (available.load(std::memory_order_acquire) != 0) {
            return false;
        }
        std::vector<float> replacement;
        try {
            replacement.assign(newCapacitySamples, 0.0f);
        } catch (const std::exception&) {
            return false;
        }
        buffer.swap(replacement);
        capacity.store(newCapacitySamples, std::memory_order_release);
        readPos = 0;
        writePos = 0;
        return true;
    }

    bool HasOverflowed() const {
        return overflowFlag.load();
    }
    void ClearOverflow() {
        overflowFlag.store(false);
    }

    size_t GetAndClearDroppedSamples() {
        return droppedSamples.exchange(0);
    }

    size_t GetAndClearRetainedSamples() {
        return retainedSamples.exchange(0);
    }

private:
    std::vector<float> buffer;
    std::atomic<size_t> capacity;
    size_t readPos;
    size_t writePos;
    std::atomic<size_t> available;
    std::atomic<bool> overflowFlag{false};
    std::atomic<size_t> droppedSamples{0};
    std::atomic<size_t> retainedSamples{0};
    std::mutex mutex;
};
