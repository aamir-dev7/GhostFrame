#pragma once

#include "common/ipc/elevation_protocol.h"
#include "common/ipc/elevation_trace_lease.h"
#include "common/ipc/elevation_windows.h"
#include "ghostframe/sensors/sensor_plugin.h"
#include "common/config/config.h"
#include "common/platform/display_flight_recorder.h"
#include <atomic>
#include <mutex>
#include <thread>
#include <memory>

namespace ce::elevation {
std::wstring InstalledOwner();
bool AuthenticateClient(HANDLE pipe, const Hello& hello, const std::wstring& owner, Handle& controller);
HardwareSensorsConfig MakeSensorConfig(const SensorRequest& request);
DWORD RestoreConfig();
SensorSample MakeSensorSample(const ce::hardware_sensors::HardwareSensorSnapshot& snapshot);

enum class TraceKind { Display, ProcessStart };

class TraceManager {
public:
    explicit TraceManager(std::wstring owner) : owner_(std::move(owner)) {}
    ~TraceManager();
    DWORD Acquire(TraceKind kind);
    void Release(TraceKind kind);
    bool ProcessStartAvailable();
    DWORD AcquireFlight();
    void ReleaseFlight();
    SealedDisplayTrace SealFlight();

private:
    DWORD StartSessionLocked();
    DWORD EnableDisplayLocked();
    void StopFlightLocked();
    void Stop();
    std::wstring owner_;
    std::mutex mutex_;
    TraceLeaseCounter leases_;
    uint64_t session_ = 0;
    bool processStartAvailable_ = false;
    Handle stop_;
    std::thread flush_;
    display_flight_recorder::Recorder flight_;
    uint32_t flightUsers_ = 0;
    uint32_t flightSeals_ = 0;
    uint64_t lastSealTickMs_ = 0;
};
}
