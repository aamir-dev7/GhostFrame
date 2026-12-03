#include "main_internal.h"

#include "frontend/app/frontend_main.h"
#include "common/platform/path_utils.h"
#include "ghostframe/elevation/startup_control.h"
#include "role_host.h"

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow) {
    if (const std::optional<int> helperResult = ce::role_host::TryRun(lpCmdLine))
        return *helperResult;

    if (HasExactCommandLineArgument(L"--ce-service-integration"))
        return static_cast<int>(ce::startup::RunElevationIntegration());
    if (HasExactCommandLineArgument(L"--ce-service-fixture"))
        return static_cast<int>(ce::startup::RunElevationFixture(HasExactCommandLineArgument(L"--ce-fixture-wait")));

    const bool informational = HasExactCommandLineArgument(L"--list-monitors");
    if (const auto startupResult = ce::startup::Bootstrap(!informational))
        return *startupResult;
    if (HasExactCommandLineArgument(L"--list-monitors"))
        return ce::monitor_selection::WriteMonitorListToStandardOutput();
    return FrontendMain(hInstance);
}
