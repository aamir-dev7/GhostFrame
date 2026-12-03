#pragma once

#include <string>

#include "screenshotter.h"

namespace ce::runtime {

ScreenshotCapture CaptureDesktopScreenshot(const std::string& directory, const std::string& colorSpace);
ScreenshotCapture CaptureRegionScreenshot(const std::string& directory, const std::string& colorSpace,
                                        int32_t vx, int32_t vy, int32_t vw, int32_t vh);

}
