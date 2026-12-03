#pragma once

#include "screenshot_encoding.h"

#include "common/capture/reserved_capture_output.h"

#include <filesystem>
#include <string>

namespace ce::screenshot {

using ce::capture_output::OutputNameSeed;
using ce::capture_output::ReservedCaptureOutput;

std::string WideToUtf8(const std::wstring& text);
bool FlushPath(const std::filesystem::path& path);
ReservedCaptureOutput ReserveScreenshotStaging(const std::filesystem::path& outputDirectory);

bool ConvertHdrToSdrScreenshot(const RawScreenshot& screenshot, float sdrWhiteNits, RawScreenshot& converted);
bool SaveHdrAvif(const std::filesystem::path& outputDirectory, const RawScreenshot& screenshot,
                 const OutputNameSeed* nameSeed, std::filesystem::path& publishedPath);

}
