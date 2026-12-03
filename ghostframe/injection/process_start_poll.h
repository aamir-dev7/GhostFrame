#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>

namespace ce::log {
class Sink;
}

namespace ce::process_start {

using StartCallback = std::function<void(DWORD pid, const std::string& imageName)>;

class Poller {
public:
    Poller() = default;
    ~Poller();

    Poller(const Poller&) = delete;
    Poller& operator=(const Poller&) = delete;

    bool Start(StartCallback callback, unsigned intervalMs);

    void Stop();

    bool IsRunning() const;

private:
    void Run();

    StartCallback callback_;
    unsigned intervalMs_ = 0;
    HANDLE thread_ = nullptr;
    HANDLE stopEvent_ = nullptr;
    std::shared_ptr<ce::log::Sink> logSink_;
};

inline constexpr unsigned kDefaultPollIntervalMs = 250;
inline constexpr unsigned kMinPollIntervalMs = 50;
inline constexpr unsigned kMaxPollIntervalMs = 2000;

inline constexpr unsigned ClampPollIntervalMs(unsigned requested) {
    return requested < kMinPollIntervalMs   ? kMinPollIntervalMs
           : requested > kMaxPollIntervalMs ? kMaxPollIntervalMs
                                            : requested;
}

}
