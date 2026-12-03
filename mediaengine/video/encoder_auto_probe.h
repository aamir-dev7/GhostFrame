#pragma once

#include <windows.h>

#include <map>
#include <string>
#include <vector>

#include "common/config/config.h"
#include "common/config/encoder_auto_request.h"

struct ID3D11Device;

namespace ce::media {

struct AutoEncoderBinding {
    std::string request;
    bool resolved = false;
    LUID adapter = {};
    std::vector<std::string> excluded;
};

struct AutoEncoderResolution {
    std::string encoder;
    std::string log;
};

class AutoEncoderLastResolutions {
public:
    void Remember(const std::string& request, const std::string& encoder);
    bool Recall(const std::string& request, std::string* encoder) const;

private:
    std::map<std::string, std::string> byRequest_;
};

AutoEncoderResolution ResolveAutoEncoderForAdapter(const std::string& request, const LUID& luid,
                                                   const VideoConfig& config,
                                                   AutoEncoderLastResolutions& lastResolutions,
                                                   const std::vector<std::string>& excluded = {});

std::string ProvisionalAutoEncoder(const std::string& request, const AutoEncoderLastResolutions& lastResolutions);

bool AdapterLuidOfDevice(ID3D11Device* device, LUID* luid);

inline bool SameAdapterLuid(const LUID& lhs, const LUID& rhs) {
    return lhs.LowPart == rhs.LowPart && lhs.HighPart == rhs.HighPart;
}

}
