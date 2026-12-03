#pragma once

#include <windows.h>

namespace ce::service_lifetime {

enum class WaitOutcome {
    kTimeout,
    kStopRequested,
    kShutdownSignaled,
    kControllerExited,
    kFailed,
};

inline WaitOutcome WaitForServiceLifetime(HANDLE stopEvent, HANDLE shutdownEvent, HANDLE controllerProcess,
                                          DWORD waitMs, HANDLE activityEvent = nullptr) {
    HANDLE handles[4] = {};
    DWORD count = 0;
    DWORD stopIndex = MAXDWORD;
    DWORD shutdownIndex = MAXDWORD;
    DWORD controllerIndex = MAXDWORD;
    DWORD activityIndex = MAXDWORD;
    if (stopEvent) {
        stopIndex = count;
        handles[count++] = stopEvent;
    }
    if (shutdownEvent) {
        shutdownIndex = count;
        handles[count++] = shutdownEvent;
    }
    if (controllerProcess) {
        controllerIndex = count;
        handles[count++] = controllerProcess;
    }
    if (activityEvent) {
        activityIndex = count;
        handles[count++] = activityEvent;
    }
    if (count == 0) {
        Sleep(waitMs);
        return WaitOutcome::kTimeout;
    }
    const DWORD result = WaitForMultipleObjects(count, handles, FALSE, waitMs);
    if (result == WAIT_TIMEOUT)
        return WaitOutcome::kTimeout;
    if (result < WAIT_OBJECT_0 + count) {
        const DWORD index = result - WAIT_OBJECT_0;
        if (index == stopIndex)
            return WaitOutcome::kStopRequested;
        if (index == shutdownIndex)
            return WaitOutcome::kShutdownSignaled;
        if (index == controllerIndex)
            return WaitOutcome::kControllerExited;
        if (index == activityIndex)
            return WaitOutcome::kTimeout;
    }
    return WaitOutcome::kFailed;
}

inline WaitOutcome WaitForServiceLifetime(HANDLE shutdownEvent, HANDLE controllerProcess, DWORD waitMs) {
    return WaitForServiceLifetime(nullptr, shutdownEvent, controllerProcess, waitMs);
}

}
