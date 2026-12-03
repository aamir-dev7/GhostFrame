#pragma once

#include <windows.h>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "common/config/application_profile.h"
#include "common/platform/present_progress.h"

namespace ce::window_heartbeat {

constexpr uint64_t kIntervalMs = 250;

struct Window {
    HWND handle = nullptr;
    DWORD processId = 0;
    DWORD threadId = 0;
    std::string processName;
    RECT rect = {};
    bool visible = false;
    bool minimized = false;
    bool cloaked = true;
    bool frame = false;
};

class Backend {
public:
    virtual ~Backend() = default;
    virtual DWORD ForegroundProcessId() = 0;
    virtual bool Enumerate(std::vector<Window>& windows) = 0;
    virtual std::string ProcessName(DWORD processId) = 0;
    virtual std::string ProcessPath(DWORD processId) { return {}; }
    virtual DWORD SendNull(const Window& window, ULONG_PTR token, SENDASYNCPROC callback) = 0;
    virtual DWORD Place(const Window& window, const RECT& rect) = 0;
};

enum class Step : uint8_t { Move, Resize };

struct TickResult {
    bool ran = false;
    bool enumerated = false;
    std::vector<DWORD> background;
    uint32_t windows = 0;
    uint32_t episodes = 0;
    uint32_t failed = 0;
    DWORD lastError = ERROR_SUCCESS;
};

class Pump {
public:
    Pump(DWORD ownerProcessId, uint64_t stallThresholdUs)
        : ownerProcessId_(ownerProcessId), stallThresholdUs_(stallThresholdUs) {}
    void Configure(const std::vector<ApplicationProfile>& profiles);
    bool Enabled() const { return enabled_ || !episodes_.empty(); }
    TickResult Tick(uint64_t nowMs, int64_t nowQpc, Backend& backend, present_progress::Tracker& progress,
                    SENDASYNCPROC callback);
    void Complete(HWND window, ULONG_PTR token, uint64_t nowMs);
    DWORD WaitMs(uint64_t nowMs) const;
    void Stop(Backend& backend);

private:
    enum class Phase : uint8_t { Nudged, Restoring, Observing, Exhausted };
    struct Probe {
        DWORD processId;
        DWORD threadId;
        ULONG_PTR token;
    };
    struct Episode {
        Window window;
        DWORD presentThread = 0;
        int64_t presentSinceQpc = 0;
        RECT target = {};
        Step step = Step::Move;
        Phase phase = Phase::Nudged;
        uint64_t detectedMs = 0;
        uint64_t phaseMs = 0;
        uint64_t returnsAtDetection = 0;
        ULONG_PTR probe = 0;
        uint64_t probeSentMs = 0;
        uint64_t probeAnsweredMs = UINT64_MAX;
        uint64_t firstReplyMs = UINT64_MAX;
    };

    std::map<DWORD, Window> SelectTargets(Backend& backend, const std::vector<Window>& windows);
    void Begin(const Window& window, const present_progress::Stall& stall, uint64_t nowMs, Backend& backend,
               present_progress::Tracker& progress, SENDASYNCPROC callback, TickResult& result);
    bool Advance(Episode& episode, const Window& current, uint64_t nowMs, Backend& backend,
                 present_progress::Tracker& progress, SENDASYNCPROC callback, TickResult& result);
    bool Nudge(Episode& episode, Step step, uint64_t nowMs, Backend& backend, TickResult& result);
    void SendProbe(Episode& episode, uint64_t nowMs, Backend& backend, SENDASYNCPROC callback, TickResult& result);
    void Cancel(Episode& episode, const std::vector<Window>& windows, Backend& backend, const char* reason,
                TickResult& result);

    DWORD ownerProcessId_;
    uint64_t stallThresholdUs_;
    std::vector<ApplicationProfile> processProfiles_;
    bool enabled_ = false;
    std::map<DWORD, std::string> names_;
    std::map<DWORD, std::string> paths_;
    std::map<DWORD, Episode> episodes_;
    std::map<DWORD, std::pair<DWORD, int64_t>> attempted_;
    std::map<HWND, Probe> probes_;
    ULONG_PTR nextToken_ = 0;
    uint64_t lastTickMs_ = 0;
    bool hasTicked_ = false;
};

DWORD SendAsyncNull(const Window& window, ULONG_PTR token, SENDASYNCPROC callback, DWORD foregroundPid = 0);
DWORD PlaceAsync(const Window& window, const RECT& rect);
uint64_t GpuTimeoutUs();

class FeedControl {
public:
    explicit FeedControl(present_progress::Feed* feed) : feed_(feed) {}
    void Steer(const std::vector<DWORD>& background, present_progress::Tracker& tracker);
    bool Live() const { return live_; }

private:
    present_progress::Feed* feed_;
    std::vector<DWORD> attempted_;
    bool live_ = false;
};

class Service {
public:
    explicit Service(std::unique_ptr<present_progress::Feed> feed = nullptr);
    ~Service();
    Service(const Service&) = delete;
    Service& operator=(const Service&) = delete;
    bool UpdateProfiles(const std::vector<ApplicationProfile>& profiles);
    void Stop();

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
