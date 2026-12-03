#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "common/ipc/elevation_protocol.h"
#include "display_stall_trace_policy.h"

class DisplayStallTraceSealer {
public:
    using Seal = std::function<bool(ce::elevation::SealedDisplayTrace&)>;
    using Move = std::function<unsigned long(const std::wstring& from, const std::wstring& to)>;

    DisplayStallTraceSealer() = default;
    DisplayStallTraceSealer(const DisplayStallTraceSealer&) = delete;
    DisplayStallTraceSealer& operator=(const DisplayStallTraceSealer&) = delete;
    ~DisplayStallTraceSealer() { Stop(); }

    void Start(Seal seal, std::wstring sessionFolder, Move move = {});
    void Request(const display_stall_trace::SealRequest& request);
    void Stop();
    void WaitIdle();

    static std::wstring DestinationName(const display_stall_trace::SealRequest& request);

private:
    void Run();
    void SealOne(const display_stall_trace::SealRequest& request);

    Seal seal_;
    Move move_;
    std::wstring folder_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::optional<display_stall_trace::SealRequest> pending_;
    bool busy_ = false;
    bool stop_ = false;
    std::atomic<uint32_t> replaced_{0};
    std::thread thread_;
};
