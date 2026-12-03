#pragma once

#include <windows.h>

#include "common/ipc/shared_defs_detail/session_namespace.h"

namespace ce::logging {

inline HANDLE LogRingReadyEvent() {
    static const HANDLE event = CreateEventW(nullptr, FALSE, FALSE, CE_SESSION_NAMESPACE L"LogRingReady_1");
    return event;
}

inline void NotifyLogConsumer() {
    if (const HANDLE event = LogRingReadyEvent())
        SetEvent(event);
}

}
