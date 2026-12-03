#include "screenshotter.h"

#include <windows.h>

#include <exception>
#include <utility>

#include "common/logging/log_privacy.h"
#include "common/logging/logging.h"

namespace ce::runtime {

Screenshotter::Screenshotter(ScreenshotHooks hooks) : hooks_(std::move(hooks)) {}

ScreenshotOutcome Screenshotter::Take(const AppConfig& config) {
    if (hooks_.overlay)
        hooks_.overlay->BeginCapture();

    ScreenshotCapture capture;
    try {
        capture = hooks_.capture(config.screenshotDir, config.screenshotColorSpace);
    } catch (const std::exception& error) {
        LogError("[Controller] Screenshot capture threw: %s", error.what());
        capture = {};
    } catch (...) {
        LogError("[Controller] Screenshot capture threw a non-standard exception");
        capture = {};
    }

    if (hooks_.overlay)
        hooks_.overlay->EndCapture(capture.saved);

    ScreenshotOutcome outcome;
    outcome.status = capture.saved ? ScreenshotStatus::Saved : ScreenshotStatus::Failed;
    outcome.paths = std::move(capture.paths);

    LogInfo("[Controller] Screenshot %s (%zu file%s)", capture.saved ? "saved" : "failed", outcome.paths.size(),
            outcome.paths.size() == 1 ? "" : "s");
    for (const std::string& path : outcome.paths)
        LogInfo("[Controller] Screenshot file: %s", ce::privacy::CollapsePathForLog(path).c_str());

    if (hooks_.notify) {
        const uint64_t now = hooks_.nowMs ? hooks_.nowMs() : GetTickCount64();
        hooks_.notify(capture.saved ? OverlayNotificationType::ScreenshotSaved : OverlayNotificationType::ScreenshotFailed,
                      now + kNotificationMs);
    }
    return outcome;
}

ScreenshotOutcome Screenshotter::TakeRegion(const AppConfig& config, int32_t vx, int32_t vy, int32_t vw, int32_t vh) {
    if (hooks_.overlay)
        hooks_.overlay->BeginCapture();

    ScreenshotCapture capture;
    try {
        if (hooks_.captureRegion) {
            capture = hooks_.captureRegion(config.screenshotDir, config.screenshotColorSpace, vx, vy, vw, vh);
        }
    } catch (const std::exception& error) {
        LogError("[Controller] Region screenshot capture threw: %s", error.what());
        capture = {};
    } catch (...) {
        LogError("[Controller] Region screenshot capture threw a non-standard exception");
        capture = {};
    }

    if (hooks_.overlay)
        hooks_.overlay->EndCapture(capture.saved);

    ScreenshotOutcome outcome;
    outcome.status = capture.saved ? ScreenshotStatus::Saved : ScreenshotStatus::Failed;
    outcome.paths = std::move(capture.paths);

    LogInfo("[Controller] Region screenshot %s (%zu file%s)", capture.saved ? "saved" : "failed", outcome.paths.size(),
            outcome.paths.size() == 1 ? "" : "s");
    for (const std::string& path : outcome.paths)
        LogInfo("[Controller] Region screenshot file: %s", ce::privacy::CollapsePathForLog(path).c_str());

    if (hooks_.notify) {
        const uint64_t now = hooks_.nowMs ? hooks_.nowMs() : GetTickCount64();
        hooks_.notify(capture.saved ? OverlayNotificationType::ScreenshotSaved : OverlayNotificationType::ScreenshotFailed,
                      now + kNotificationMs);
    }
    return outcome;
}

}
