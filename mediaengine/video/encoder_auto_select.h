#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "common/config/encoder_auto_request.h"

namespace ce::media {

std::vector<std::string> AutoEncoderCandidates(const std::vector<encoder_auto::CodecFamily>& families,
                                               uint32_t vendorId);

struct AutoEncoderProbeResult {
    bool usable = false;
    std::string detail;
};

using AutoEncoderProbe = std::function<AutoEncoderProbeResult(const std::string& encoder, bool tenBit)>;

struct AutoEncoderChoice {
    std::string encoder;
    bool tenBit = false;
    size_t probes = 0;
    std::string trail;
};

AutoEncoderChoice ChooseAutoEncoder(const std::vector<std::string>& candidates, bool wantTenBit,
                                    const AutoEncoderProbe& probe);

}
