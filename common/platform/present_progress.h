#pragma once

#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <vector>

namespace ce::present_progress {

struct Stall {
    bool stalled = false;
    DWORD threadId = 0;
    int64_t sinceQpc = 0;
    uint64_t openUs = 0;
    uint64_t lastIntervalUs = 0;
    bool multiplane = false;
};

struct Totals {
    uint64_t starts = 0;
    uint64_t returns = 0;
    uint64_t losses = 0;
    bool returnsDelivered = false;
};

class Tracker {
public:
    explicit Tracker(int64_t qpcFrequency) : frequency_(qpcFrequency > 0 ? qpcFrequency : 1) {}

    void Track(const std::vector<DWORD>& processIds);
    void Reset();

    void ObserveStart(DWORD processId, DWORD threadId, int64_t qpc, bool multiplane);
    void ObserveReturn(DWORD processId, DWORD threadId, int64_t qpc);
    void ObserveLoss();

    Stall Inspect(DWORD processId, int64_t nowQpc, uint64_t thresholdUs) const;
    bool StillOpen(DWORD processId, DWORD threadId, int64_t sinceQpc) const;
    uint64_t Returns(DWORD processId) const;
    Totals Snapshot() const;

    static constexpr std::size_t kMaxThreadsPerProcess = 32;

private:
    struct Thread {
        int64_t lastEventQpc = 0;
        int64_t lastStartQpc = 0;
        uint64_t lastIntervalUs = 0;
        bool open = false;
        bool multiplane = false;
    };
    struct Process {
        std::map<DWORD, Thread> threads;
        uint64_t returns = 0;
    };

    uint64_t ToUs(int64_t qpcDelta) const;
    Thread& ThreadOf(Process& process, DWORD threadId);

    mutable std::mutex mutex_;
    const int64_t frequency_;
    std::map<DWORD, Process> processes_;
    Totals totals_;
};

class Feed {
public:
    virtual ~Feed() = default;
    virtual bool Start(Tracker& tracker) = 0;
    virtual void Stop() = 0;
    virtual bool Running() const = 0;
};

}
