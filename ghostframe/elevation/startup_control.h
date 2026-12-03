#pragma once

#include "startup_preferences.h"
#include <optional>

namespace ce::startup {
std::optional<int> Bootstrap(bool controller);
std::optional<int> TryRunSetup();
std::optional<int> TryRunInstallerSetup();
bool Busy();
std::wstring ServiceStatusText();

DWORD RequestElevationService(bool install);
DWORD RequestClientAutostart(const AutostartTarget& target, bool enable);
DWORD RequestLaunchElevated(bool elevated);
std::optional<unsigned long> TakeSetupResult();
std::optional<unsigned long> WaitSetupResult();
ElevationServiceState QueryElevationServiceState();
ElevationServiceState QueryServiceState(const wchar_t* serviceName);
AutostartState QueryClientAutostart(const AutostartTarget& target);
#if defined(CE_UNIT_TESTS)
inline constexpr wchar_t kPerUserRunSubkey[] = L"\\Software\\GhostFrame_UT\\Run";
#else
inline constexpr wchar_t kPerUserRunSubkey[] = L"\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
#endif
inline constexpr wchar_t kProductPerUserRunSubkey[] = L"\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
AutostartTarget ApplicationAutostartTarget();
bool IsApplicationAutostart(const AutostartTarget& target);
std::wstring AutostartCommandLine(const AutostartTarget& target);
std::wstring AutostartTaskName(const AutostartTarget& target);

DWORD RunElevationIntegration();
DWORD RunElevationFixture(bool waitForLoss);
DWORD RunIntegrationSetup(bool install, const Preferences& preferences);
DWORD ConfigureAutostart(const Preferences& preferences, bool administratorAccount);
DWORD ConfigureClientAutostart(const AutostartTarget& target, Registration mode);
DWORD InstallElevationService();
DWORD ValidateSensorRuntime(const std::wstring& directory);
DWORD RemoveElevationService();
DWORD WaitElevationServiceRemoved();
}
