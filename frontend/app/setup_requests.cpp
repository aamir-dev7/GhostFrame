#include "frontend/app/setup_requests.h"

#include <algorithm>
#include <string>

namespace ce::frontend {
namespace {

void Log(ghostframe::Runtime& runtime, ghostframe::LogLevel level, const std::string& text) {
    if (runtime)
        (void)runtime.log(level, text);
}

std::wstring SettingFailedText(const char* message) {
    unsigned long code = 0;
    if (message && WindowsErrorOf(message, code))
        return L"The setting could not be applied (Windows error " + std::to_wstring(code) +
               L"). The previous preference was retained.";
    return L"The setting could not be applied. The previous preference was retained.";
}

}

TraySetupState SetupRequests::State(const ghostframe::Runtime& runtime) const {
    ce_setup_status_t status{};
    (void)runtime.setupStatus(status);
    return BuildTraySetupState(status, StartupBusy());
}

bool SetupRequests::StartupBusy() const {
    return !pending_.empty();
}

bool SetupRequests::Start(ghostframe::Runtime& runtime, int32_t action, TrayCommand command) {
    ce_request_t request = 0;
    const ghostframe::Status admitted = runtime.setup(action, &request);
    if (!admitted) {
        Log(runtime, ghostframe::LogLevel::Warning,
            std::string("[Setup] action ") + std::to_string(action) + " not admitted: " + admitted.message());
        return false;
    }
    pending_.push_back(Pending{request, command});
    Log(runtime, ghostframe::LogLevel::Info, "[Setup] action " + std::to_string(action) + " requested");
    return true;
}

void SetupRequests::Command(ghostframe::Runtime& runtime, TrayCommand command) {
    if (!runtime || StartupBusy())
        return;
    ce_setup_status_t status{};
    (void)runtime.setupStatus(status);
    const TraySetupState shown = BuildTraySetupState(status, false);
    switch (command) {
        case TrayCommand::ToggleService:
            Start(runtime, shown.serviceChecked ? CE_SETUP_ELEVATION_SERVICE_REMOVE : CE_SETUP_ELEVATION_SERVICE_INSTALL,
                  command);
            return;
        case TrayCommand::ToggleElevated:
            Start(runtime, shown.elevatedChecked ? CE_SETUP_LAUNCH_ELEVATED_OFF : CE_SETUP_LAUNCH_ELEVATED_ON,
                  command);
            return;
        case TrayCommand::ToggleAutostart:
            Start(runtime, shown.autostartChecked ? CE_SETUP_CLIENT_AUTOSTART_OFF : CE_SETUP_CLIENT_AUTOSTART_ON,
                  command);
            return;
        case TrayCommand::RepairAutostart:
            // Issued from OnReady, never from the tray menu.
            return;
    }
}

bool SetupRequests::Completed(ghostframe::Runtime& runtime, uint64_t request, ce_status_t status, const char* message) {
    const auto found = std::find_if(pending_.begin(), pending_.end(),
                                    [request](const Pending& item) { return item.request == request; });
    if (found == pending_.end())
        return false;
    pending_.erase(found);
    if (status == CE_OK) {
        Log(runtime, ghostframe::LogLevel::Info,
            "[Startup] Tray preference applied; process elevation changes on the next launch");
    } else if (status == CE_E_CANCELED) {
        Log(runtime, ghostframe::LogLevel::Info, "[Startup] Setup canceled; previous preferences retained");
    } else if (status == CE_E_BUSY) {
        Log(runtime, ghostframe::LogLevel::Info, "[Startup] Setup request ignored: another setup action is in flight");
    } else {
        Log(runtime, ghostframe::LogLevel::Warning,
            std::string("[Startup] Setup failed (status=") + std::to_string(status) +
                "); previous preferences retained");
        (void)SettingFailedText(message);
    }
    return true;
}

void SetupRequests::OnReady(ghostframe::Runtime& runtime) {
    // One-shot autostart self-heal: if the user opted in (stored preference)
    // but the registration is missing/mismatched - installer role failed,
    // entry deleted, folder moved - the runtime re-registers it now instead
    // of leaving the user to find the tray toggle after the next reboot.
    // When the preference is off or absent (portable run) this is a no-op.
    if (runtime && !StartupBusy())
        Start(runtime, CE_SETUP_CLIENT_AUTOSTART_REPAIR, TrayCommand::RepairAutostart);
}

}
