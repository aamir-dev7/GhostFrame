#include "runtime/core/runtime_internal.h"

#include "ghostframe/display_timing/present_progress_feed.h"
#include "ghostframe/roles/role_entries.h"
#include "common/logging/logging.h"
#include "common/platform/ansi_path.h"
#include "common/platform/package_module.h"
#include "common/platform/runtime_package_paths.h"
#include "runtime/core/helper_transport.h"
#include "runtime/core/service_policy.h"
#include "runtime/core/store_settings_source.h"
#include "runtime/desktop/desktop_overlay.h"
#include "runtime/desktop/global_hotkeys.h"
#include "runtime/screenshot/screenshot_capture.h"

#include <filesystem>

namespace ce::engine {
namespace {
constexpr ce::runtime::RoleEntries kProductionRoleEntries{&ce::role::RunInjectRole, &ce::role::RunMediaRole,
                                                          &ce::role::RunLoggerRole};

class DesktopOverlayPresence final : public DesktopPresence {
public:
    explicit DesktopOverlayPresence(HINSTANCE windowModule) : overlay_(windowModule) {}
    bool Apply(const AppConfig& config, const char* reason) override { return overlay_.Apply(config, reason); }
    void OnStartIntent(RecordingStartIntent intent) override { overlay_.OnStartIntent(intent); }
    void OnFinalizing() override { overlay_.OnFinalizing(); }
    void BeginCapture() override { overlay_.BeginCapture(); }
    void EndCapture(bool saved) override { overlay_.EndCapture(saved); }
    void Stop() override { overlay_.Stop(); }

private:
    ce::runtime::DesktopOverlay overlay_;
};
}

std::unique_ptr<Runtime> Runtime::Create(const RuntimeOptions& options, ce_status_t* status) {
    auto session = std::make_unique<ProcessSession>();
    ce::runtime::SessionClaim::Refusal refusal = ce::runtime::SessionClaim::Refusal::None;
    DWORD claimError = ERROR_SUCCESS;
    session->claim = ce::runtime::SessionClaim::TryAcquire(ce::runtime::kSessionClaimName, &refusal, &claimError);
    if (!session->claim) {
        if (refusal == ce::runtime::SessionClaim::Refusal::Held) {
            OutputDebugStringA("[Runtime] another GhostFrame runtime holds this Windows session\n");
            if (status)
                *status = CE_E_BUSY;
        } else {
            char text[96];
            snprintf(text, sizeof(text), "[Runtime] the session claim cannot be created (error=%lu)\n", claimError);
            OutputDebugStringA(text);
            if (status)
                *status = CE_E_INTERNAL;
        }
        return nullptr;
    }

    RuntimeParts parts;
    parts.options = options;
    std::string configPath = options.configPath;
    std::wstring roleHost = options.roleHost;
    const std::wstring configPathWide =
        options.configPathWide.empty() ? ce::runtime::ActiveCodePagePathToWide(options.configPath) : options.configPathWide;
    const std::filesystem::path packageConfig =
        (std::filesystem::path(ce::package::PackageDirectory()) / L"config.ini").lexically_normal();
    std::function<unsigned long()> restoreMissingConfig;
    if (!configPathWide.empty() &&
        _wcsicmp(std::filesystem::path(configPathWide).lexically_normal().c_str(), packageConfig.c_str()) == 0)
        restoreMissingConfig = &ce::runtime::RestoreConfigThroughElevationService;
    parts.store = std::make_shared<ce::runtime::SettingsStore>(configPathWide, nullptr, std::move(restoreMissingConfig));
    parts.settings = MakeStoreSettings(parts.store);
    const ce::engine::HelperTransportChoice transports = ce::engine::ChooseHelperTransports(
        options.features, parts.settings->Current().helperIsolation, kProductionRoleEntries);
    ce::runtime::ThreadRoleSetup threads;
    threads.entries = kProductionRoleEntries;
    threads.transports = transports.transports;
    threads.processTuning = (options.features & CE_FEATURE_PROCESS_TUNING) != 0;
    threads.roleHostPath = roleHost.empty() ? ce::ansi_path::ModulePathW(nullptr) : roleHost;
    threads.packageDir =
        options.packageDir.empty() ? ce::ansi_path::ParentDirectoryW(threads.roleHostPath) : options.packageDir;
    ce::package::SetRoleHostExecutable(threads.roleHostPath);
    LogInfo("[RoleHost] helpers run from %s (%s)",
            ce::ansi_path::CompatiblePath(std::filesystem::path(threads.roleHostPath).filename().wstring()).c_str(),
            (options.features & CE_FEATURE_SELF_ROLE_HOST) != 0 ? "client executable" : "package");
    threads.logsRoot = options.logsRoot;
    threads.currentConfig = [store = parts.store]() { return *store->Current(); };
    if (!options.logsRoot.empty()) {
        const AppConfig& config = parts.settings->Current();
        ce::runtime::DiagnosticsOptions diagnostics;
        diagnostics.logsRoot = options.logsRoot;
        diagnostics.crashHandler = (options.features & CE_FEATURE_CRASH_HANDLER) != 0;
        diagnostics.loggerEnabled = ShouldStartLoggerProcess(config);
        diagnostics.sensorEnabled = ShouldStartSensorProcess(config, false);
        session->diagnostics = ce::runtime::DiagnosticsSession::Open(diagnostics, config);
        if (session->diagnostics && IsAnyLoggingEnabled(config.logLevel))
            threads.sessionDir = options.logsRoot + "\\" + session->diagnostics->SessionName();
    }
    session->residueBaseline = ce::runtime::SampleThisProcess();
    LogInfo("%s", ce::engine::DescribeHelperTransports(transports).c_str());
    parts.makeChildren = [configPath, roleHost, threads](void (*pump)(), bool (*accepting)()) {
        return std::unique_ptr<ce::runtime::HostChildren>(std::make_unique<ce::runtime::ChildSupervisor>(
            configPath.c_str(), pump, accepting, roleHost.empty() ? nullptr : roleHost.c_str(), threads));
    };
    parts.session = std::move(session);
    const HINSTANCE windowModule = options.windowModule ? options.windowModule : GetModuleHandleW(nullptr);
    parts.makeDesktop = [windowModule]() {
        return std::unique_ptr<DesktopPresence>(std::make_unique<DesktopOverlayPresence>(windowModule));
    };
    parts.hotkeys = &SystemHotkeys();
    parts.setup = &ce::runtime::SystemSetupBackend();
    parts.capture = &ce::runtime::CaptureDesktopScreenshot;
    parts.captureRegion = &ce::runtime::CaptureRegionScreenshot;
    parts.makeLauncher = [packageDir = threads.packageDir](const AppConfig& snapshot) {
        return std::make_unique<ce::runtime::TargetLauncher>(snapshot, packageDir);
    };
    parts.clock = SystemClock();
    parts.vulkanResidency = true;
    parts.heartbeat = true;
    parts.makePresentFeed = &ce::present_progress::MakeTraceFeed;
    parts.recoverRecordings = [packageDir = threads.packageDir](const volatile long* cancel) {
        std::vector<RecoveredRecordingInfo> infos;
        for (const ce::role::RecoveredRecording& recording : ce::role::RecoverInterruptedRecordings(packageDir, cancel)) {
            const std::u8string utf8 = std::filesystem::path(recording.output).u8string();
            infos.push_back(RecoveredRecordingInfo{std::string(reinterpret_cast<const char*>(utf8.data()), utf8.size()),
                                                   recording.endUs});
        }
        return infos;
    };
    return RuntimeFactory::Assemble(std::move(parts), status);
}

}

extern "C" int32_t ce_role_host_main(void) {
    return ce::role::RunClientHelperLaunch();
}
