#pragma once

#include "common/config/config.h"
#include "common/ipc/process_ipc.h"
#include "common/ipc/inject_control_channel.h"
#include "common/ipc/command_outcome.h"
#include "common/ipc/media_finalization.h"
#include "common/ipc/role_context.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ce::runtime {
enum class HostChild { Inject, Media, Logger, Sensors };
struct AuxiliaryServices {
    bool logger = false;
    bool sensors = false;
    bool restartSensors = false;
};

using RoleEntry = int (*)(ce::role::RoleContext& context, const AppConfig& config);

struct RoleEntries {
    RoleEntry inject = nullptr;
    RoleEntry media = nullptr;
    RoleEntry logger = nullptr;
};

enum class HelperTransport : uint8_t { Process, Thread };
struct HelperTransports {
    HelperTransport inject = HelperTransport::Process;
    HelperTransport media = HelperTransport::Process;
    HelperTransport logger = HelperTransport::Process;
};

struct ThreadRoleSetup {
    RoleEntries entries;
    HelperTransports transports;
    bool processTuning = false;
    std::wstring packageDir;
    std::wstring roleHostPath;
    std::string sessionDir;
    std::string logsRoot;
    std::function<AppConfig()> currentConfig;
};

struct FinalizedMedia {
    uint64_t recordingRequest = 0;
    ce::media_result::Resolution resolution;
};

class HostChildren {
public:
    virtual ~HostChildren() = default;
    virtual bool Ensure(HostChild child, uint32_t timeoutMs = 0) = 0;
    virtual bool Ready(HostChild child) const = 0;
    virtual bool Present(HostChild child) const = 0;
    virtual bool Running(HostChild child) const = 0;
    virtual bool Send(HostChild child, ProcessCommand command, const char* payload = nullptr,
                      ProcessResponse* response = nullptr, uint32_t timeoutMs = 1000) = 0;
    virtual void SendToAll(ProcessCommand command) = 0;
    virtual void RetireMedia(uint64_t recordingRequest) = 0;
    virtual std::vector<FinalizedMedia> CollectFinalizedMedia() = 0;
    virtual uint32_t FinalizingCount() const = 0;
    virtual ce::ipc::CommandOutcome StopRecording(HostChild child, uint32_t timeoutMs) = 0;
    virtual void Service(AuxiliaryServices services, const std::function<void()>& beforeRecovery = {}) = 0;
    virtual void ReconfigureServices(AuxiliaryServices services) = 0;
    virtual bool StopSensorsForSetup() = 0;
    virtual void ResumeSensorsAfterSetup() = 0;
    virtual bool Shutdown() = 0;

    virtual ce::ipc::ControlResult PublishRecordingIntent(RecordingStartIntent intent) = 0;
    virtual ce::ipc::ControlResult PublishNotification(OverlayNotificationType type, uint64_t expiry) = 0;
    virtual ce::ipc::ControlResult ReadRecordingHealth(ce::ipc::RecordingHealthObservation& observation) = 0;
    virtual void ClearMediaFailure(uint32_t failure, bool mediaGone) = 0;
    virtual ce::ipc::InjectControlChannel InjectChannel() const = 0;
};

class ChildSupervisor final : public HostChildren {
public:
    ChildSupervisor(const char* configPath, void (*pumpMessages)(), bool (*acceptingWork)(),
                    const wchar_t* executable = nullptr, ThreadRoleSetup threads = {});
    ~ChildSupervisor() override;
    ChildSupervisor(const ChildSupervisor&) = delete;
    ChildSupervisor& operator=(const ChildSupervisor&) = delete;

    bool Ensure(HostChild child, uint32_t timeoutMs = 0) override;
    bool Ready(HostChild child) const override;
    bool Present(HostChild child) const override;
    bool Running(HostChild child) const override;
    bool Send(HostChild child, ProcessCommand command, const char* payload = nullptr,
              ProcessResponse* response = nullptr, uint32_t timeoutMs = 1000) override;
    void SendToAll(ProcessCommand command) override;
    void RetireMedia(uint64_t recordingRequest) override;
    std::vector<FinalizedMedia> CollectFinalizedMedia() override;
    uint32_t FinalizingCount() const override;
    ce::ipc::CommandOutcome StopRecording(HostChild child, uint32_t timeoutMs) override;
    void Service(AuxiliaryServices services, const std::function<void()>& beforeRecovery = {}) override;
    void ReconfigureServices(AuxiliaryServices services) override;
    bool StopSensorsForSetup() override;
    void ResumeSensorsAfterSetup() override;
    bool Shutdown() override;

    ce::ipc::ControlResult PublishRecordingIntent(RecordingStartIntent intent) override;
    ce::ipc::ControlResult PublishNotification(OverlayNotificationType type, uint64_t expiry) override;
    ce::ipc::ControlResult ReadRecordingHealth(ce::ipc::RecordingHealthObservation& observation) override;
    void ClearMediaFailure(uint32_t failure, bool mediaGone) override;
    ce::ipc::InjectControlChannel InjectChannel() const override;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};
}
