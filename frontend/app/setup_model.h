#pragma once

#include "include/ghostframe/ghostframe.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace ce::frontend {

enum class TrayCommand : uint8_t {
    ToggleService,
    ToggleElevated,
    ToggleAutostart,
    // Internal only (never shown in the tray menu): issued once at startup so
    // a missing autostart registration repairs itself. See SetupRequests::OnReady.
    RepairAutostart,
};

enum class UpdateCommand : uint8_t {
    InstallReady,
    CheckNow,
    ToggleAuto,
    ToggleChannel,
    ToggleAutoInstall,
};

struct TraySetupState {
    bool serviceChecked = false;
    bool elevatedChecked = false;
    bool autostartChecked = false;
    bool busy = false;
    std::wstring serviceText = L"Use elevation service (not installed)";
    // Filled in by the frontend from the updater (not part of the runtime
    // setup status): a downloaded update waiting for the user, and the
    // "check automatically" preference.
    bool updateReady = false;
    bool updateBusy = false;
    bool autoUpdateChecked = true;
    bool betaUpdateChecked = false;
    bool autoInstallChecked = true;
    std::wstring updateVersion;
};

std::wstring ElevationServiceLabel(int32_t state);

bool ElevationServiceRegistered(int32_t state);

TraySetupState BuildTraySetupState(const ce_setup_status_t& status, bool startupBusy);

bool WindowsErrorOf(std::string_view message, unsigned long& code);

}
