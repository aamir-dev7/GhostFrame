#pragma once

#include "runtime/children/host_children.h"

#include <cstdint>
#include <string>

enum class HelperIsolation : uint8_t;

namespace ce::engine {

enum class IsolationSource : uint8_t { Default, Feature, Setting };

struct HelperTransportChoice {
    ce::runtime::HelperTransports transports;
    bool isolated = false;
    IsolationSource source = IsolationSource::Default;
};

HelperTransportChoice ChooseHelperTransports(uint32_t features, HelperIsolation setting,
                                             const ce::runtime::RoleEntries& entries);

std::string DescribeHelperTransports(const HelperTransportChoice& choice);

}
