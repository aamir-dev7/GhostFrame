#pragma once

#include "runtime/core/event_draft.h"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>

namespace ce::engine {

class EventQueue {
public:
    static constexpr uint32_t kDefaultCapacity = 1024;
    static constexpr uint32_t kMaxCapacity = 1u << 20;
    static constexpr size_t kDefaultReservedTextBytes = 512;
    static constexpr int32_t kMaxEventType = 63;

    using ClockUsFn = int64_t (*)() noexcept;

    struct Allocator {
        void* (*allocate)(size_t bytes) noexcept = nullptr;
        void (*release)(void* block) noexcept = nullptr;
    };

    struct Options {
        uint32_t capacity = kDefaultCapacity;
        ClockUsFn clock = nullptr;
        Allocator allocator;
    };

    struct Stats {
        uint32_t capacity = 0;
        uint32_t pending = 0;
        uint32_t outstanding = 0;
        uint32_t reserved = 0;
        uint64_t unannounced = 0;
        uint64_t droppedTotal = 0;
        uint64_t deliveredTotal = 0;
    };

private:
    struct Record;

public:
    class Reservation {
    public:
        Reservation() noexcept = default;
        Reservation(Reservation&& other) noexcept;
        Reservation& operator=(Reservation&& other) noexcept;
        Reservation(const Reservation&) = delete;
        Reservation& operator=(const Reservation&) = delete;
        ~Reservation();
        explicit operator bool() const noexcept {
            return record_ != nullptr;
        }
        void Cancel() noexcept;

    private:
        friend class EventQueue;
        EventQueue* queue_ = nullptr;
        Record* record_ = nullptr;
    };

    static std::unique_ptr<EventQueue> Create(const Options& options, ce_status_t* status = nullptr);
    ~EventQueue();
    EventQueue(const EventQueue&) = delete;
    EventQueue& operator=(const EventQueue&) = delete;

    Reservation Reserve(size_t textBytes = kDefaultReservedTextBytes, uint32_t pathSlots = 0) noexcept;
    bool PushReserved(Reservation&& reservation, const EventDraft& draft) noexcept;
    bool PushState(const EventDraft& draft) noexcept;

    ce_status_t Next(uint32_t timeoutMs, const ce_event_t** out) noexcept;
    ce_status_t Release(const ce_event_t* event) noexcept;

    void* Handle() const noexcept {
        return handle_;
    }
    Stats GetStats() const noexcept;

private:
    struct List {
        Record* head = nullptr;
        Record* tail = nullptr;
        uint32_t count = 0;
        void PushBack(Record* record) noexcept;
        void Unlink(Record* record) noexcept;
        Record* PopFront() noexcept;
    };

    explicit EventQueue(const Options& options);

    Record* AllocateRecord(size_t textBytes, uint32_t pathSlots) noexcept;
    void FreeRecord(Record* record) noexcept;
    void FreeChain(Record* chain) noexcept;
    Record* FillRecord(Record* record, const EventDraft& draft, int64_t nowUs, bool coalescible) noexcept;
    bool Admit(Record* record, Record*& freeChain) noexcept;
    void CollapseStatePending(Record*& freeChain) noexcept;
    bool DeliverableLocked() const noexcept;
    bool UpdateSignalLocked() noexcept;
    bool TryDeliverLocked(const ce_event_t** out, uint64_t& noticeCount) noexcept;
    Stats StatsLocked() const noexcept;
    bool NoteMisuse() noexcept;
    void CancelReservation(Record* record) noexcept;
    int64_t NowUs() const noexcept;

    const uint32_t capacity_;
    const ClockUsFn clock_;
    const Allocator allocator_;
    void* handle_ = nullptr;

    mutable std::mutex mutex_;
    std::condition_variable deliverable_;
    List pending_;
    List outstanding_;
    uint32_t used_ = 0;
    bool noticeOutstanding_ = false;
    uint32_t reservations_ = 0;
    uint64_t unannounced_ = 0;
    uint64_t droppedTotal_ = 0;
    uint64_t deliveredTotal_ = 0;
    uint64_t sequence_ = 0;
    uint64_t noticesDelivered_ = 0;
    uint64_t refusedReservations_ = 0;
    uint64_t refusedMisuse_ = 0;
    uint64_t refusedReleases_ = 0;
    bool signaled_ = false;
};

}
