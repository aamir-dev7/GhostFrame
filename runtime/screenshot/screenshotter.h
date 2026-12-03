#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "common/config/config.h"
#include "common/ipc/shared_defs.h"

namespace ce::runtime {

class ScreenshotOverlay {
public:
    virtual ~ScreenshotOverlay() = default;
    virtual void BeginCapture() = 0;
    virtual void EndCapture(bool saved) = 0;
};

enum class ScreenshotStatus : uint8_t {
    Saved,
    Failed,
};

struct ScreenshotOutcome {
    ScreenshotStatus status = ScreenshotStatus::Failed;
    std::vector<std::string> paths;
};

struct ScreenshotCapture {
    bool saved = false;
    std::vector<std::string> paths;
};

struct ScreenshotHooks {
    std::function<ScreenshotCapture(const std::string& directory, const std::string& colorSpace)> capture;
    std::function<ScreenshotCapture(const std::string& directory, const std::string& colorSpace,
                                    int32_t vx, int32_t vy, int32_t vw, int32_t vh)>
        captureRegion;
    ScreenshotOverlay* overlay = nullptr;
    std::function<void(OverlayNotificationType type, uint64_t expiryTick)> notify;
    std::function<uint64_t()> nowMs;
};

class Screenshotter {
public:
    static constexpr uint64_t kNotificationMs = 2000;

    explicit Screenshotter(ScreenshotHooks hooks);

    ScreenshotOutcome Take(const AppConfig& config);
    ScreenshotOutcome TakeRegion(const AppConfig& config, int32_t vx, int32_t vy, int32_t vw, int32_t vh);

private:
    ScreenshotHooks hooks_;
};

}
