#pragma once

#include <cstdint>

#include "common/ipc/shared_defs.h"

namespace ce::status_overlay {

constexpr uint32_t kDarkAckTimeoutMs = 300;

enum class DarkHandshake : uint8_t {
    kNoConsumer,
    kAcknowledged,
    kTimedOut,
};

const char* DarkHandshakeName(DarkHandshake handshake);

void SetControllerPid(uint32_t controllerPid);

void SignalSync();

DarkHandshake RequestDarkForCapture(CaptureState& runtimeState, const char* reason,
                                    uint32_t ackTimeoutMs = kDarkAckTimeoutMs);

void ReleaseDarkForCapture(CaptureState& runtimeState, const char* reason);

}
