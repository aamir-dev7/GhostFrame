#pragma once

#include "common/setup/startup_policy.h"

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct HardwareSensorsConfig;

namespace ce::runtime {

enum class SetupAction : int32_t {
    SensorDriverInstall = 1,
    SensorDriverUninstall,
    ElevationServiceInstall,
    ElevationServiceRemove,
    ClientAutostartOn,
    ClientAutostartOff,
    LaunchElevatedOn,
    LaunchElevatedOff,
    SensorOfferDismiss,
    ClientAutostartRepair,
};

bool IsKnownSetupAction(int32_t value);

ce::startup::AutostartTarget ClientAutostartTarget(std::wstring executable, std::wstring arguments);

struct SetupStatus {
    bool sensorDriverInstalled = false;
    int32_t elevationServiceState = -1;
    bool clientAutostart = false;
    bool sensorDriverOffer = false;
    bool launchElevated = false;
    bool elevationServicePreferred = false;
};

struct SetupCompletion {
    uint64_t request = 0;
    unsigned long win32Result = 0;
};

class SetupBackend {
public:
    virtual ~SetupBackend() = default;

    virtual ce::startup::AutostartTarget ClientTarget() = 0;
    virtual unsigned long RequestElevationService(bool install) = 0;
    virtual unsigned long RequestClientAutostart(const ce::startup::AutostartTarget& target, bool enable) = 0;
    // Default keeps other backends (tests) working; the system backend routes
    // to ce::startup::RequestAutostartRepair.
    virtual unsigned long RequestAutostartRepair(const ce::startup::AutostartTarget&) {
        return ERROR_NOT_SUPPORTED;
    }
    virtual std::optional<unsigned long> TakeSetupResult() = 0;
    virtual std::optional<unsigned long> WaitSetupResult() = 0;
    virtual ce::startup::ElevationServiceState QueryElevationServiceState() = 0;
    virtual ce::startup::AutostartState QueryClientAutostart(const ce::startup::AutostartTarget& target) = 0;

    virtual unsigned long RequestDriverInstall() = 0;
    virtual unsigned long RequestDriverUninstall() = 0;
    virtual std::optional<unsigned long> TakeDriverSetupResult() = 0;
    virtual std::optional<unsigned long> WaitDriverSetupResult() = 0;
    virtual bool IsDriverInstalled() = 0;

    virtual bool LaunchElevated() = 0;
    virtual bool ElevationServicePreferred() = 0;
    virtual bool SensorLibraryPresent() = 0;
    virtual bool SensorOfferSuppressed() = 0;
    virtual unsigned long RequestLaunchElevated(bool enable) = 0;
    virtual void DismissSensorOffer() = 0;
};

SetupBackend& SystemSetupBackend();

unsigned long RestoreConfigThroughElevationService();

SetupStatus ReadSetupStatus(SetupBackend& backend, const HardwareSensorsConfig& sensors);

class SetupActions {
public:
    explicit SetupActions(SetupBackend& backend);
    SetupActions(const SetupActions&) = delete;
    SetupActions& operator=(const SetupActions&) = delete;

    unsigned long Start(uint64_t request, SetupAction action);
    std::vector<SetupCompletion> Collect();
    SetupStatus Status(const HardwareSensorsConfig& sensors);
    bool Busy() const;
    std::optional<SetupCompletion> Shutdown();

private:
    struct InFlight {
        uint64_t request = 0;
        SetupAction action = SetupAction::SensorDriverInstall;
    };

    SetupBackend& backend_;
    std::optional<InFlight> inFlight_;
};

}
