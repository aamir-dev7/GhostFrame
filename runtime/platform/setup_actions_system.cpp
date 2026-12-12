#include "setup_actions.h"

#include <windows.h>

#include "ghostframe/elevation/elevation_client.h"
#include "ghostframe/elevation/startup_control.h"
#include "common/ipc/elevation_windows.h"

#include <cwchar>
#include <filesystem>

namespace ce::runtime {
namespace {

ce::startup::AutostartTarget SystemClientTarget() {
    const std::wstring executable = ce::elevation::ExecutablePath();
    if (_wcsicmp(std::filesystem::path(executable).filename().c_str(), L"GhostFrame.exe") == 0)
        return ce::startup::ApplicationAutostartTarget();
    return ClientAutostartTarget(executable, L"");
}

class SystemSetupBackendImpl final : public SetupBackend {
public:
    ce::startup::AutostartTarget ClientTarget() override {
        return SystemClientTarget();
    }
    unsigned long RequestElevationService(bool install) override {
        return ce::startup::RequestElevationService(install);
    }
    unsigned long RequestClientAutostart(const ce::startup::AutostartTarget& target, bool enable) override {
        return ce::startup::RequestClientAutostart(target, enable);
    }
    unsigned long RequestAutostartRepair(const ce::startup::AutostartTarget& target) override {
        return ce::startup::RequestAutostartRepair(target);
    }
    std::optional<unsigned long> TakeSetupResult() override {
        return ce::startup::TakeSetupResult();
    }
    std::optional<unsigned long> WaitSetupResult() override {
        return ce::startup::WaitSetupResult();
    }
    ce::startup::ElevationServiceState QueryElevationServiceState() override {
        return ce::startup::QueryElevationServiceState();
    }
    ce::startup::AutostartState QueryClientAutostart(const ce::startup::AutostartTarget& target) override {
        return ce::startup::QueryClientAutostart(target);
    }

    unsigned long RequestDriverInstall() override {
        return ERROR_NOT_SUPPORTED;
    }
    unsigned long RequestDriverUninstall() override {
        return ERROR_NOT_SUPPORTED;
    }
    std::optional<unsigned long> TakeDriverSetupResult() override {
        return std::nullopt;
    }
    std::optional<unsigned long> WaitDriverSetupResult() override {
        return std::nullopt;
    }
    bool IsDriverInstalled() override {
        return false;
    }
    bool LaunchElevated() override {
        return ce::startup::ReadPreferences().elevated;
    }
    bool ElevationServicePreferred() override {
        return ce::startup::ReadPreferences().service;
    }
    bool SensorLibraryPresent() override {
        return false;
    }
    bool SensorOfferSuppressed() override {
        return true;
    }
    unsigned long RequestLaunchElevated(bool enable) override {
        return ce::startup::RequestLaunchElevated(enable);
    }
    void DismissSensorOffer() override {}
};

}

SetupBackend& SystemSetupBackend() {
    static SystemSetupBackendImpl backend;
    return backend;
}

unsigned long RestoreConfigThroughElevationService() {
    return ce::elevation::RestoreConfigThroughService();
}

}
