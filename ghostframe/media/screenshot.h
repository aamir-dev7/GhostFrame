#pragma once

#include <string>
#include <vector>

struct ScreenshotResult {
    bool saved = false;
    std::vector<std::string> paths;
};

ScreenshotResult TakeScreenshot(const std::string& screenshotDir, const std::string& colorSpace = "both");
ScreenshotResult TakeRegionScreenshot(const std::string& screenshotDir, const std::string& colorSpace,
                                      int32_t vx, int32_t vy, int32_t vw, int32_t vh);
