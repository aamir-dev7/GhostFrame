#pragma once

#include <atomic>
#include <cstdint>
#include <new>
#include <optional>
#include <type_traits>
#include <vector>

namespace ce {

enum class RingBufferPolicy {
    DropNew,
    DropOld,
    Overwrite,
    Block
};

struct RingBufferOrdering {
    std::memory_order writeIndexLoad;
    std::memory_order writeIndexStore;
    std::memory_order readIndexLoad;
    std::memory_order readIndexStore;
    std::memory_order elementAccess;

    static constexpr RingBufferOrdering AcquireRelease() {
        return {
            std::memory_order_acquire,
            std::memory_order_release,
            std::memory_order_acquire,
            std::memory_order_release,
            std::memory_order_relaxed
        };
    }

    static constexpr RingBufferOrdering Sequential() {
        return {std::memory_order_seq_cst, std::memory_order_seq_cst, std::memory_order_seq_cst,
                std::memory_order_seq_cst, std::memory_order_seq_cst};
    }

    static constexpr RingBufferOrdering Relaxed() {
        return {std::memory_order_relaxed, std::memory_order_relaxed, std::memory_order_relaxed,
                std::memory_order_relaxed, std::memory_order_relaxed};
    }
};

inline constexpr RingBufferOrdering DefaultOrdering = RingBufferOrdering::AcquireRelease();

template <typename T>
class RingBufferBase {
public:
    virtual ~RingBufferBase() = default;

    virtual bool Push(const T& item) = 0;
    virtual bool Pop(T& item) = 0;
    virtual bool Peek(T& item) const = 0;
    virtual bool Skip() = 0;
    virtual void Clear() = 0;

    virtual size_t Size() const = 0;
    virtual size_t Capacity() const = 0;
    virtual bool Empty() const = 0;
    virtual bool Full() const = 0;
    virtual size_t Available() const = 0;

    virtual uint64_t DroppedCount() const = 0;
    virtual void ResetDroppedCount() = 0;
};

template <typename T, size_t N>
class LockFreeRingBuffer : public RingBufferBase<T> {
    static_assert(N > 0, "Ring buffer size must be greater than 0");
    static_assert((N & (N - 1)) == 0, "Ring buffer size must be power of 2 for efficient modulo");
    static_assert(std::is_copy_assignable_v<T>,
                  "Ring buffer element type must be copy-assignable (Push/Pop use operator=)");

public:
    static constexpr size_t CapacityValue = N;
    static constexpr size_t IndexMask = N - 1;

    explicit LockFreeRingBuffer(RingBufferPolicy policy = RingBufferPolicy::DropNew,
                                RingBufferOrdering ordering = DefaultOrdering)
        : policy_(policy),
          ordering_(ordering) {}

    LockFreeRingBuffer(const LockFreeRingBuffer&) = delete;
    LockFreeRingBuffer& operator=(const LockFreeRingBuffer&) = delete;
    LockFreeRingBuffer(LockFreeRingBuffer&&) = delete;
    LockFreeRingBuffer& operator=(LockFreeRingBuffer&&) = delete;

    bool Push(const T& item) override {
        uint32_t wIdx = writeIndex_.load(ordering_.writeIndexLoad);
        uint32_t rIdx = readIndex_.load(ordering_.readIndexLoad);

        if ((wIdx - rIdx) >= N) {
            droppedCount_.fetch_add(1, std::memory_order_relaxed);
            return false;
        }

        buffer_[wIdx & IndexMask] = item;

        std::atomic_thread_fence(std::memory_order_release);

        writeIndex_.store(wIdx + 1, ordering_.writeIndexStore);

        return true;
    }

    bool Pop(T& item) override {
        uint32_t rIdx = readIndex_.load(ordering_.readIndexLoad);
        uint32_t wIdx = writeIndex_.load(ordering_.writeIndexLoad);

        if (rIdx == wIdx) {
            return false;
        }

        std::atomic_thread_fence(std::memory_order_acquire);

        item = buffer_[rIdx & IndexMask];

        readIndex_.store(rIdx + 1, ordering_.readIndexStore);

        return true;
    }

    bool Peek(T& item) const override {
        uint32_t rIdx = readIndex_.load(ordering_.readIndexLoad);
        uint32_t wIdx = writeIndex_.load(ordering_.writeIndexLoad);

        if (rIdx == wIdx) {
            return false;
        }

        std::atomic_thread_fence(std::memory_order_acquire);

        item = buffer_[rIdx & IndexMask];
        return true;
    }

    bool Skip() override {
        uint32_t rIdx = readIndex_.load(ordering_.readIndexLoad);
        uint32_t wIdx = writeIndex_.load(ordering_.writeIndexLoad);

        if (rIdx == wIdx) {
            return false;
        }

        readIndex_.store(rIdx + 1, ordering_.readIndexStore);
        return true;
    }

    void Clear() override {
        readIndex_.store(writeIndex_.load(std::memory_order_relaxed), ordering_.readIndexStore);
    }

    size_t Size() const override {
        uint32_t wIdx = writeIndex_.load(ordering_.writeIndexLoad);
        uint32_t rIdx = readIndex_.load(ordering_.readIndexLoad);
        return wIdx - rIdx;
    }

    size_t Capacity() const override {
        return N;
    }

    bool Empty() const override {
        return readIndex_.load(ordering_.readIndexLoad) == writeIndex_.load(ordering_.writeIndexLoad);
    }

    bool Full() const override {
        uint32_t wIdx = writeIndex_.load(ordering_.writeIndexLoad);
        uint32_t rIdx = readIndex_.load(ordering_.readIndexLoad);
        return (wIdx - rIdx) >= N;
    }

    size_t Available() const override {
        return N - Size();
    }

    uint64_t DroppedCount() const override {
        return droppedCount_.load(std::memory_order_relaxed);
    }

    void ResetDroppedCount() override {
        droppedCount_.store(0, std::memory_order_relaxed);
    }

    uint32_t WriteIndex() const {
        return writeIndex_.load(ordering_.writeIndexLoad);
    }
    uint32_t ReadIndex() const {
        return readIndex_.load(ordering_.readIndexLoad);
    }
    void SetWriteIndex(uint32_t idx) {
        writeIndex_.store(idx, ordering_.writeIndexStore);
    }
    void SetReadIndex(uint32_t idx) {
        readIndex_.store(idx, ordering_.readIndexStore);
    }

    T& operator[](size_t index) {
        return buffer_[index & IndexMask];
    }
    const T& operator[](size_t index) const {
        return buffer_[index & IndexMask];
    }

protected:
    alignas(alignof(T)) T buffer_[N];

    alignas(64) std::atomic<uint32_t> writeIndex_{0};

    alignas(64) std::atomic<uint32_t> readIndex_{0};

    std::atomic<uint64_t> droppedCount_{0};

    RingBufferPolicy policy_;
    RingBufferOrdering ordering_;
};

template <typename T>
class DynamicRingBuffer : public RingBufferBase<T> {
public:
    explicit DynamicRingBuffer(size_t capacity = 1024, RingBufferPolicy policy = RingBufferPolicy::DropNew,
                               RingBufferOrdering ordering = DefaultOrdering)
        : capacity_(capacity),
          policy_(policy),
          ordering_(ordering) {
        buffer_.resize(capacity);
    }

    DynamicRingBuffer(const DynamicRingBuffer&) = delete;
    DynamicRingBuffer& operator=(const DynamicRingBuffer&) = delete;

    DynamicRingBuffer(DynamicRingBuffer&& other) noexcept
        : buffer_(std::move(other.buffer_)),
          capacity_(other.capacity_),
          writeIndex_(other.writeIndex_.load()),
          readIndex_(other.readIndex_.load()),
          droppedCount_(other.droppedCount_.load()),
          policy_(other.policy_),
          ordering_(other.ordering_) {
        other.capacity_ = 0;
        other.writeIndex_.store(0, std::memory_order_relaxed);
        other.readIndex_.store(0, std::memory_order_relaxed);
    }

    DynamicRingBuffer& operator=(DynamicRingBuffer&& other) noexcept {
        if (this != &other) {
            buffer_ = std::move(other.buffer_);
            capacity_ = other.capacity_;
            writeIndex_.store(other.writeIndex_.load());
            readIndex_.store(other.readIndex_.load());
            droppedCount_.store(other.droppedCount_.load());
            policy_ = other.policy_;
            ordering_ = other.ordering_;
            other.capacity_ = 0;
            other.writeIndex_.store(0, std::memory_order_relaxed);
            other.readIndex_.store(0, std::memory_order_relaxed);
        }
        return *this;
    }

    bool Push(const T& item) override {
        if (capacity_ == 0) {
            droppedCount_.fetch_add(1, std::memory_order_relaxed);
            return false;
        }

        uint32_t wIdx = writeIndex_.load(ordering_.writeIndexLoad);
        uint32_t rIdx = readIndex_.load(ordering_.readIndexLoad);

        if ((wIdx - rIdx) >= capacity_) {
            droppedCount_.fetch_add(1, std::memory_order_relaxed);
            return false;
        }

        buffer_[wIdx % capacity_] = item;
        std::atomic_thread_fence(std::memory_order_release);
        writeIndex_.store(wIdx + 1, ordering_.writeIndexStore);

        return true;
    }

    bool Pop(T& item) override {
        uint32_t rIdx = readIndex_.load(ordering_.readIndexLoad);
        uint32_t wIdx = writeIndex_.load(ordering_.writeIndexLoad);

        if (rIdx == wIdx) {
            return false;
        }

        std::atomic_thread_fence(std::memory_order_acquire);
        item = buffer_[rIdx % capacity_];
        readIndex_.store(rIdx + 1, ordering_.readIndexStore);

        return true;
    }

    bool Peek(T& item) const override {
        uint32_t rIdx = readIndex_.load(ordering_.readIndexLoad);
        uint32_t wIdx = writeIndex_.load(ordering_.writeIndexLoad);

        if (rIdx == wIdx) {
            return false;
        }

        std::atomic_thread_fence(std::memory_order_acquire);
        item = buffer_[rIdx % capacity_];
        return true;
    }

    bool Skip() override {
        uint32_t rIdx = readIndex_.load(ordering_.readIndexLoad);
        uint32_t wIdx = writeIndex_.load(ordering_.writeIndexLoad);

        if (rIdx == wIdx) {
            return false;
        }

        readIndex_.store(rIdx + 1, ordering_.readIndexStore);
        return true;
    }

    void Clear() override {
        readIndex_.store(writeIndex_.load(std::memory_order_relaxed), ordering_.readIndexStore);
    }

    size_t Size() const override {
        uint32_t wIdx = writeIndex_.load(ordering_.writeIndexLoad);
        uint32_t rIdx = readIndex_.load(ordering_.readIndexLoad);
        return wIdx - rIdx;
    }

    size_t Capacity() const override {
        return capacity_;
    }

    bool Empty() const override {
        return readIndex_.load(ordering_.readIndexLoad) == writeIndex_.load(ordering_.writeIndexLoad);
    }

    bool Full() const override {
        uint32_t wIdx = writeIndex_.load(ordering_.writeIndexLoad);
        uint32_t rIdx = readIndex_.load(ordering_.readIndexLoad);
        return (wIdx - rIdx) >= capacity_;
    }

    size_t Available() const override {
        return capacity_ - Size();
    }

    uint64_t DroppedCount() const override {
        return droppedCount_.load(std::memory_order_relaxed);
    }

    void ResetDroppedCount() override {
        droppedCount_.store(0, std::memory_order_relaxed);
    }

    void Resize(size_t newCapacity) {
        buffer_.resize(newCapacity);
        capacity_ = newCapacity;
        Clear();
    }

private:
    std::vector<T> buffer_;
    size_t capacity_;

    alignas(64) std::atomic<uint32_t> writeIndex_{0};
    alignas(64) std::atomic<uint32_t> readIndex_{0};
    std::atomic<uint64_t> droppedCount_{0};

    RingBufferPolicy policy_;
    RingBufferOrdering ordering_;
};

template <size_t N>
using FrameRingBufferUnified = LockFreeRingBuffer<struct FrameSlot, N>;

using AudioRingBufferUnified = DynamicRingBuffer<float>;

template <typename T, size_t N>
using PendingFrameRingBuffer = LockFreeRingBuffer<T, N>;

}

#define CE_DECLARE_RING_BUFFER(type, name, size) alignas(64) ce::LockFreeRingBuffer<type, size> name

#define CE_RING_BUFFER_SIZE_CHECK(buf, expected_size) \
    static_assert(sizeof(buf) == (expected_size), "Ring buffer size mismatch")
