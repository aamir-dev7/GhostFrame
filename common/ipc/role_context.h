#pragma once

#include "common/ipc/process_ipc.h"

#include <cstdint>
#include <memory>
#include <string>

namespace ce::log {
class Sink;
}

namespace ce::role {
struct RoleContext {
    ProcessMode mode = ProcessMode::Controller;
    bool ownsProcess = true;
    bool processTuning = true;
    RoleChannel* channel = nullptr;
    HANDLE stopEvent = nullptr;
    uint32_t controllerPid = 0;
    std::wstring packageDir;
    std::wstring roleHostPath;
    std::string configPath;
    std::string logsRoot;
    std::string recordingId;
    void* latencyChannelHandle = nullptr;
    void* resultSlotHandle = nullptr;
    std::shared_ptr<ce::log::Sink> logSink;
};
}
