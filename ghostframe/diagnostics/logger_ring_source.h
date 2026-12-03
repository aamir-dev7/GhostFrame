#pragma once

#include <windows.h>

#include <cstdint>

#include "common/ipc/shared_defs.h"

struct LoggerDiscovery {
    uint32_t injectPid = 0;
    char logsPath[sizeof(DiscoveryInfo::logsPath)] = {};
};

struct LoggerRing {
    SharedMemoryLayout* shm = nullptr;
    HANDLE handle = nullptr;
};

class LoggerRingSource {
public:
    virtual ~LoggerRingSource() = default;
    virtual bool ReadDiscovery(LoggerDiscovery& discovery) = 0;
    virtual LoggerRing OpenRing(uint32_t pid) = 0;
    virtual void CloseRing(LoggerRing& ring) = 0;
};

class SharedLoggerRings final : public LoggerRingSource {
public:
    bool ReadDiscovery(LoggerDiscovery& discovery) override;
    LoggerRing OpenRing(uint32_t pid) override;
    void CloseRing(LoggerRing& ring) override;
};
