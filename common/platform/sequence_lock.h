#pragma once

#include <atomic>
#include <cstdint>
#include <intrin.h>
#include <thread>
#include <type_traits>

namespace ce {

template <typename T>
class SequenceLock {
public:
    static_assert(sizeof(T) <= 1024, "SequenceLock data should fit in cache line for efficiency");
    static_assert(std::is_trivially_copyable_v<T>, "SequenceLock requires trivially copyable data");

    SequenceLock() : sequence_(0), data_{} {}

    SequenceLock(const SequenceLock&) = delete;
    SequenceLock& operator=(const SequenceLock&) = delete;

    template <typename CopyFunc>
    bool Read(T& out, CopyFunc copyFunc) const {
        constexpr int MAX_RETRIES = 100;

        for (int retry = 0; retry < MAX_RETRIES; ++retry) {
            uint32_t seqBefore = sequence_.load(std::memory_order_acquire);

            while (seqBefore & 1) {
                std::this_thread::yield();
                seqBefore = sequence_.load(std::memory_order_acquire);
            }

            copyFunc(data_, out);

            uint32_t seqAfter = sequence_.load(std::memory_order_acquire);

            if (seqBefore == seqAfter) {
                return true;
            }

        }

        return false;
    }

    bool Read(T& out) const {
        return Read(out, [](const T& src, T& dest) { dest = src; });
    }

    template <typename CopyFunc>
    void Write(const T& source, CopyFunc copyFunc) {
        uint32_t seq = sequence_.load(std::memory_order_relaxed);
        uint32_t desired;
        do {
            desired = seq + 1;
            if ((desired & 1) == 0) {
                desired++;
            }
        } while (!sequence_.compare_exchange_weak(seq, desired, std::memory_order_acq_rel, std::memory_order_relaxed));

        copyFunc(data_, source);

        sequence_.store(desired + 1, std::memory_order_release);
    }

    void Write(const T& source) {
        Write(source, [](T& dest, const T& src) { dest = src; });
    }

    uint32_t GetSequence() const {
        return sequence_.load(std::memory_order_acquire);
    }

    bool IsWriting() const {
        return (sequence_.load(std::memory_order_acquire) & 1) != 0;
    }

private:
    alignas(64) std::atomic<uint32_t> sequence_;

    alignas(alignof(T)) T data_;
};

template <typename T>
class VersionedConfig {
public:
    bool ReadIfChanged(T& out, uint32_t& lastVersion) const {
        constexpr int MAX_RETRIES = 100;

        for (int retry = 0; retry < MAX_RETRIES; ++retry) {
            uint32_t seqBefore = lock_.GetSequence();

            if (seqBefore == lastVersion) {
                return false;
            }

            if (seqBefore & 1) {
                std::this_thread::yield();
                continue;
            }

            if (!lock_.Read(out)) {
                return false;
            }

            uint32_t seqAfter = lock_.GetSequence();
            if (seqBefore == seqAfter) {
                lastVersion = seqAfter;
                return true;
            }
        }

        return false;
    }

    bool Read(T& out) const {
        return lock_.Read(out);
    }

    void Write(const T& source) {
        lock_.Write(source);
    }

    uint32_t GetVersion() const {
        return lock_.GetSequence();
    }

private:
    SequenceLock<T> lock_;
};

}

extern "C" {
typedef struct {
    std::atomic<uint32_t> sequence;
    char data[1024];
} SequenceLockHeader;

inline uint32_t SequenceLock_ReadBegin(const SequenceLockHeader* header) {
    uint32_t seq;
    while ((seq = header->sequence.load(std::memory_order_acquire)) & 1u) {
        _mm_pause();
    }
    return seq;
}

inline bool SequenceLock_ReadRetry(const SequenceLockHeader* header, uint32_t startSeq) {
    uint32_t current = header->sequence.load(std::memory_order_acquire);
    return (current != startSeq) || (current & 1);
}
}
