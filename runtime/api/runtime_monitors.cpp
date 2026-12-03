#include "include/ghostframe/ghostframe.h"

#include "common/platform/monitor_selection.h"
#include "runtime/api/monitor_list.h"
#include "runtime/api/runtime_handle.h"

extern "C" ce_status_t ce_enumerate_monitors(ce_monitor_info_t* items, uint32_t item_size, uint32_t capacity,
                                             uint32_t* count) {
    return ce::capi::RunGuarded("ce_enumerate_monitors", [&]() -> ce_status_t {
        return ce::capi::EnumerateMonitors([]() { return ce::monitor_selection::ListMonitors(); }, items, item_size,
                                           capacity, count);
    });
}
