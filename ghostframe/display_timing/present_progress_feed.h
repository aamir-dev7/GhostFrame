#pragma once

#include <windows.h>
#include <evntrace.h>

#include <functional>
#include <memory>

#include "ghostframe/elevation/elevation_client.h"
#include "ghostframe/injection/process_start_trace_consumer.h"
#include "common/logging/log_meter.h"
#include "common/platform/display_timing_etw.h"
#include "common/platform/present_progress.h"

namespace ce::present_progress {

struct TraceEnvironment {
    std::function<bool()> serviceConfigured;
    std::function<bool()> acquireServiceLease;
    std::function<void()> releaseServiceLease;
    std::function<ULONG(TRACEHANDLE*, const wchar_t*)> openOwnSession;
    std::function<void(TRACEHANDLE, const wchar_t*)> stopOwnSession;
    std::function<TRACEHANDLE(EVENT_TRACE_LOGFILEW*)> open;
    std::function<ULONG(TRACEHANDLE)> consume;
    std::function<void(TRACEHANDLE)> close;
};

class TraceFeed final : public Feed {
public:
    enum class Source { Service, OwnSession };

    explicit TraceFeed(TraceEnvironment env);
    ~TraceFeed() override;
    TraceFeed(const TraceFeed&) = delete;
    TraceFeed& operator=(const TraceFeed&) = delete;

    bool Start(Tracker& tracker) override;
    void Stop() override;
    bool Running() const override;

    static void Route(const EVENT_RECORD& event, Tracker& tracker);

private:
    static void WINAPI EventRecordCallback(EVENT_RECORD* event);
    static ULONG WINAPI BufferCallback(EVENT_TRACE_LOGFILEW* trace);

    bool TrySource(Source source);
    bool Acquire();
    void Release();

    TraceEnvironment env_;
    ce::process_start::TraceConsumer consumer_;
    Tracker* tracker_ = nullptr;
    Source source_ = Source::Service;
    TRACEHANDLE ownSession_ = 0;
    ULONG ownSessionStatus_ = 0;
    bool ownSessionRefused_ = false;
    ULONG eventsLost_ = 0;
    wchar_t sessionName_[display_timing_etw::kTraceSessionNameCapacity] = {};
    ce::log_meter::ChangeGate unavailableLogGate_;
};

std::unique_ptr<Feed> MakeTraceFeed();

}
