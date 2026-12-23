// Pure-policy tests: no GPU, no runtime, no Windows services. They pin the
// decisions that are easy to break silently (VRAM clamp, webcam placement,
// capacity estimate, cache serialization, update manifest parsing).

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "common/capture/capture_policy/constants.h"
#include "common/capture/encoder_capacity_policy.h"
#include "common/update/update_policy.h"
#include "installer/hardware_summary.h"
#include "mediaengine/video/webcam_renderer.h"

namespace {

int g_failures = 0;

#define CHECK(condition)                                                                                       \
    do {                                                                                                       \
        if (!(condition)) {                                                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                                    \
            ++g_failures;                                                                                      \
        }                                                                                                      \
    } while (0)

void TestVramClamp() {
    using ce::capture_policy::ClampWgcVramBudgetMb;
    CHECK(ClampWgcVramBudgetMb(3000, 0) == 3000);
    CHECK(ClampWgcVramBudgetMb(3000, 8192) == 3000);
    CHECK(ClampWgcVramBudgetMb(3000, 4096) == 2048);
    CHECK(ClampWgcVramBudgetMb(512, 4096) == 512);
    CHECK(ClampWgcVramBudgetMb(3000, 100) == 3000);
}

void TestWebcamPlacement() {
    const RECT bottomRight = ComputeWebcamRect(1920, 1080, 1280, 720, 25, 0, 16);
    CHECK(bottomRight.right - bottomRight.left == 480);
    CHECK(bottomRight.bottom - bottomRight.top == 270);
    CHECK(bottomRight.left == 1920 - 480 - 16);
    CHECK(bottomRight.top == 1080 - 270 - 16);

    const RECT topLeft = ComputeWebcamRect(1920, 1080, 1280, 720, 25, 3, 16);
    CHECK(topLeft.left == 16);
    CHECK(topLeft.top == 16);

    const RECT tall = ComputeWebcamRect(1080, 1920, 720, 1280, 50, 1, 0);
    CHECK(tall.right <= 1080);
    CHECK(tall.bottom <= 1920);
    CHECK((tall.right - tall.left) % 2 == 0);
    CHECK((tall.bottom - tall.top) % 2 == 0);

    const RECT invalid = ComputeWebcamRect(0, 1080, 1280, 720, 25, 0, 0);
    CHECK(invalid.right == invalid.left && invalid.bottom == invalid.top);
}

void TestCapacityEstimate() {
    std::vector<ce::capture::EncoderCapacityEntry> entries;
    ce::capture::EncoderCapacityEntry entry;
    entry.encoder = "hevc_nvenc";
    entry.width = 1920;
    entry.height = 1080;
    entry.preset = "p6";
    entry.fps = 60;
    entry.encodeMsX100 = 800;  // 8 ms
    entry.samples = 500;
    entries.push_back(entry);
    entry.width = 2560;
    entry.height = 1440;
    entry.encodeMsX100 = 1600;  // 16 ms -> 62.5 fps
    entries.push_back(entry);

    const ce::capture::CapacityEstimate estimate = ce::capture::EstimateCapacity(entries, "hevc_nvenc", 60);
    CHECK(estimate.hasData);
    CHECK(estimate.entry && estimate.entry->width == 2560);
    CHECK(std::abs(estimate.sustainableFps - 62.5) < 0.001);
    CHECK(!estimate.fitsConfiguredFps);  // 16 ms > 80% of 16.67 ms

    CHECK(!ce::capture::EstimateCapacity(entries, "h264_mf").hasData);
    CHECK(!ce::capture::EstimateCapacity(entries, "hevc_nvenc", 120).hasData);
}

void TestCapacityCacheRoundTrip() {
    std::vector<ce::capture::EncoderCapacityEntry> entries(2);
    entries[0].encoder = "hevc_nvenc";
    entries[0].width = 1920;
    entries[0].height = 1080;
    entries[0].preset = "p6";
    entries[0].fps = 60;
    entries[0].encodeMsX100 = 800;
    entries[0].samples = 500;
    entries[1].encoder = "h264_mf";
    entries[1].width = 1280;
    entries[1].height = 720;
    entries[1].preset = "speed";
    entries[1].fps = 30;
    entries[1].encodeMsX100 = 2100;
    entries[1].samples = 300;

    const std::string text = ce::capture::SerializeCapacityCache(entries);
    std::vector<ce::capture::EncoderCapacityEntry> parsed;
    CHECK(ce::capture::ParseCapacityCache(text, parsed));
    CHECK(parsed.size() == 2);
    CHECK(parsed[0].encoder == "hevc_nvenc" && parsed[0].width == 1920 && parsed[0].encodeMsX100 == 800);
    CHECK(parsed[1].encoder == "h264_mf" && parsed[1].samples == 300);

    // Malformed lines are skipped, not trusted.
    std::vector<ce::capture::EncoderCapacityEntry> bad;
    CHECK(ce::capture::ParseCapacityCache("[capacity]\nentry=broken\n", bad));
    CHECK(bad.empty());
}

void TestUpdateManifest() {    const std::string json =
        R"({"version":"0.1.7","build":8,)"
        R"("setupUrl":"https://github.com/aamir-dev7/GhostFrame/releases/download/v0.1.7/GhostFrameSetup.exe",)"
        R"("setupSha256":"B538C96AC4DB2AE0F6518868FA1CA3B0F99E8E1E82E7B35AA4ED88380EF31465",)"
        R"("setupSize":30629335})";
    ce::update::ReleaseInfo release;
    CHECK(ce::update::ParseLatestJson(json, false, &release));
    CHECK(release.channel == "stable");  // older manifests omit channel
    CHECK(release.sha256 == "b538c96ac4db2ae0f6518868fa1ca3b0f99e8e1e82e7b35aa4ed88380ef31465");
    CHECK(ce::update::IsNewerRelease(release, "0.1.6", 7));
    CHECK(!ce::update::IsNewerRelease(release, "0.1.7", 8));

    ce::update::ReleaseInfo beta;
    CHECK(ce::update::ParseLatestJson(
        R"({"version":"0.1.8","build":9,)"
        R"("setupUrl":"https://github.com/aamir-dev7/GhostFrame/releases/download/v0.1.8/GhostFrameSetup.exe",)"
        R"("setupSha256":"b538c96ac4db2ae0f6518868fa1ca3b0f99e8e1e82e7b35aa4ed88380ef31465",)"
        R"("setupSize":30629335,"channel":"beta"})",
        false, &beta));
    CHECK(beta.channel == "beta");
}

void TestHardwareSummary() {
    const std::wstring summary = ce::setup::DescribeHardwareSummary(L"C:\\");
    CHECK(!summary.empty());
    CHECK(summary.find(L"Your PC:") != std::wstring::npos);
    CHECK(summary.find(L"Recommended:") != std::wstring::npos);
    char narrow[1024] = {};
    WideCharToMultiByte(CP_UTF8, 0, summary.c_str(), -1, narrow, sizeof(narrow), nullptr, nullptr);
    std::printf("hardware summary:\n%s\n", narrow);
}

}  // namespace

int main() {
    TestVramClamp();
    TestWebcamPlacement();
    TestCapacityEstimate();
    TestCapacityCacheRoundTrip();
    TestUpdateManifest();
    TestHardwareSummary();
    if (g_failures == 0) {
        std::printf("All policy tests passed\n");
        return 0;
    }
    std::printf("%d policy test(s) failed\n", g_failures);
    return 1;
}
