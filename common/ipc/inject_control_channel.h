#pragma once

#include <windows.h>
#include <cstdint>
#include <string>

enum class RecordingStartIntent : uint8_t;
enum class OverlayNotificationType : uint32_t;

namespace ce::ipc {

enum class ControlStatus { Ok, Unavailable, MappingFailed, InvalidDiscovery, InvalidSharedMemory, StaleTarget };

struct ControlResult {
    ControlStatus status = ControlStatus::Unavailable;
    uint32_t injectPid = 0;
    explicit operator bool() const { return status == ControlStatus::Ok; }
};

struct RecordingHealthObservation {
    bool live = false;
    bool audioOnly = false;
    int64_t liveSince = 0;
    uint32_t failure = 0;
    uint64_t mediaEnded = 0;
};

struct InjectOwner {
    HANDLE waitable = nullptr;
    uint32_t pid = 0;
};

class InjectControlChannel {
public:
    explicit InjectControlChannel(HANDLE expectedProcess = nullptr, const wchar_t* discoveryName = nullptr);
    explicit InjectControlChannel(InjectOwner owner, const wchar_t* discoveryName = nullptr);
    ControlResult PublishRecordingIntent(RecordingStartIntent intent) const;
    ControlResult PublishNotification(OverlayNotificationType type, uint64_t expiry) const;
    ControlResult ReadRecordingHealth(RecordingHealthObservation& observation) const;
    ControlResult ConsumeRecordingFailure(uint32_t expectedFailure) const;
    ControlResult ClearDeadMediaState() const;
    ControlResult PublishCaptureTarget(uint32_t captureMode, uint32_t targetPid, const char* targetExe) const;
    ControlResult ReadCaptureTarget(uint32_t& captureMode, uint32_t& targetPid, std::string& targetExe) const;

private:
    InjectOwner owner_;
    bool bound_ = false;
    const wchar_t* discoveryName_ = nullptr;
};

}
