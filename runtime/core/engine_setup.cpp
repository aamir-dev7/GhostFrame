#include "runtime/core/engine_internal.h"

#include "common/logging/logging.h"

#include <windows.h>

#include <mutex>
#include <string>

namespace ce::engine {
namespace {

ce_status_t StatusOf(unsigned long win32Result) {
    switch (win32Result) {
        case ERROR_SUCCESS:
            return CE_OK;
        case ERROR_BUSY:
            return CE_E_BUSY;
        case ERROR_CANCELLED:
            return CE_E_CANCELED;
        default:
            return CE_E_PROCESS;
    }
}

std::string MessageOf(unsigned long win32Result) {
    return win32Result == ERROR_SUCCESS ? std::string() : "Windows error " + std::to_string(win32Result);
}

}

void Engine::PublishSensorSettings() {
    HardwareSensorsConfig sensors = parts_.settings->Current().hardwareSensors;
    std::lock_guard<std::mutex> lock(shared_.mutex);
    shared_.hardwareSensors = std::move(sensors);
}

void Engine::StartSetup(PendingCommand& pending) {
    if (!setupActions_) {
        shared_.events->PushReserved(std::move(pending.completion),
                                     CommandCompletedEvent(pending.request, CE_E_UNSUPPORTED,
                                                           "platform setup is not available in this runtime"));
        return;
    }
    if (pending.command.setupAction == static_cast<int32_t>(ce::runtime::SetupAction::SensorOfferDismiss)) {
        parts_.setup->DismissSensorOffer();
        LogInfo("[Setup] request=%llu driver offer declined (don't ask again)",
                static_cast<unsigned long long>(pending.request));
        shared_.events->PushReserved(std::move(pending.completion), CommandCompletedEvent(pending.request, CE_OK));
        return;
    }
    if (setupActions_->Busy()) {
        shared_.events->PushReserved(std::move(pending.completion),
                                     CommandCompletedEvent(pending.request, CE_E_BUSY,
                                                           "another setup action is in flight"));
        return;
    }
    const auto action = static_cast<ce::runtime::SetupAction>(pending.command.setupAction);
    const bool removesDriver = action == ce::runtime::SetupAction::SensorDriverUninstall;
    if (removesDriver && !children_->StopSensorsForSetup()) {
        children_->ResumeSensorsAfterSetup();
        LogWarn("[Setup] request=%llu sensor helper did not exit; driver removal not started",
                static_cast<unsigned long long>(pending.request));
        shared_.events->PushReserved(std::move(pending.completion),
                                     CommandCompletedEvent(pending.request, CE_E_PROCESS,
                                                           "sensor helper did not exit; the driver was not removed"));
        return;
    }
    const unsigned long started = setupActions_->Start(pending.request, action);
    if (started != ERROR_SUCCESS) {
        if (removesDriver)
            children_->ResumeSensorsAfterSetup();
        shared_.events->PushReserved(std::move(pending.completion),
                                     CommandCompletedEvent(pending.request, StatusOf(started),
                                                           MessageOf(started)));
        return;
    }
    setupPending_ = SetupPending{pending.request, std::move(pending.completion)};
}

void Engine::CollectSetup() {
    if (!setupActions_ || !setupPending_)
        return;
    for (const ce::runtime::SetupCompletion& done : setupActions_->Collect())
        FinishSetup(done.win32Result);
}

void Engine::FinishSetup(unsigned long win32Result) {
    if (!setupPending_) {
        LogWarn("[Setup] completion result=%lu arrived with no pending request; dropped", win32Result);
        return;
    }
    if (children_)
        children_->ResumeSensorsAfterSetup();
    SetupPending finished = std::move(*setupPending_);
    setupPending_.reset();
    shared_.events->PushReserved(std::move(finished.completion),
                                 CommandCompletedEvent(finished.request, StatusOf(win32Result), MessageOf(win32Result)));
}

void Engine::ShutdownSetup() {
    if (!setupActions_)
        return;
    const std::optional<ce::runtime::SetupCompletion> done = setupActions_->Shutdown();
    if (!setupPending_)
        return;
    if (done) {
        FinishSetup(done->win32Result);
        return;
    }
    if (children_)
        children_->ResumeSensorsAfterSetup();
    SetupPending finished = std::move(*setupPending_);
    setupPending_.reset();
    shared_.events->PushReserved(std::move(finished.completion),
                                 CommandCompletedEvent(finished.request, CE_E_INVALID_STATE,
                                                       "the setup action has no result at shutdown"));
}

}
