#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct IDXGIAdapter1;

namespace ce::media {

inline constexpr uint32_t kVendorNvidia = 0x10DE;
inline constexpr uint32_t kVendorAmd = 0x1002;
inline constexpr uint32_t kVendorIntel = 0x8086;

uint32_t EncoderVendorId(const std::string& encoderName);

struct AdapterCandidate {
    LUID luid = {};
    uint32_t vendorId = 0;
    bool software = false;
    bool drivesTargetMonitor = false;
};

struct AdapterChoice {
    size_t index = SIZE_MAX;
    const char* reason = "none";
    bool crossAdapterCapture = false;
    bool encoderVendorMissing = false;
    bool autoEncoderMissing = false;
};

AdapterChoice ChooseScreenGrabAdapter(const std::vector<AdapterCandidate>& candidates, uint32_t encoderVendor,
                                      const std::function<bool(size_t index)>& hasAutoEncoder = {});

IDXGIAdapter1* SelectScreenGrabAdapter(const std::string& encoderName, const std::string& captureMonitor,
                                       std::string* log,
                                       const std::function<bool(const LUID& adapter)>& hasAutoEncoder = {});

}
