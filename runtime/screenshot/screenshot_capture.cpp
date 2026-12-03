#include "screenshot_capture.h"

#include <utility>

#include "ghostframe/media/screenshot.h"

namespace ce::runtime {

ScreenshotCapture CaptureDesktopScreenshot(const std::string& directory, const std::string& colorSpace) {
    ScreenshotResult result = TakeScreenshot(directory, colorSpace);
    return {result.saved, std::move(result.paths)};
}

ScreenshotCapture CaptureRegionScreenshot(const std::string& directory, const std::string& colorSpace,
                                        int32_t vx, int32_t vy, int32_t vw, int32_t vh) {
    ScreenshotResult result = TakeRegionScreenshot(directory, colorSpace, vx, vy, vw, vh);
    return {result.saved, std::move(result.paths)};
}

}
