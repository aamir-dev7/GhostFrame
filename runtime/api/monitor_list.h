#pragma once

#include "include/ghostframe/ghostframe.h"
#include "common/platform/monitor_selection.h"

#include <functional>
#include <vector>

namespace ce::capi {

using MonitorListing = std::function<std::vector<ce::monitor_selection::MonitorInfo>()>;

ce_status_t EnumerateMonitors(const MonitorListing& listing, ce_monitor_info_t* items, uint32_t itemSize,
                              uint32_t capacity, uint32_t* count);

}
