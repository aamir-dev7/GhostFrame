#include "include/ghostframe/ghostframe.h"

#include "common/logging/logging.h"
#include "runtime/api/capi_text.h"
#include "runtime/api/runtime_handle.h"
#include "runtime/core/core.h"
#include "runtime/inject/game_detection.h"

#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ce::capi {
namespace {

constexpr size_t kMaxGameSelectorBytes = 512;

ce_status_t SubmitGameEdit(const char* entryPoint, ce_runtime_t* handle, ce::engine::CommandKind kind,
                           const char* exeText, ce_request_t* out) {
    return RunGuarded(entryPoint, [&]() -> ce_status_t {
        if (out)
            *out = 0;
        if (!exeText)
            return CE_E_INVALID_ARGUMENT;
        ce_runtime* runtime = ResolveRuntime(handle, entryPoint);
        if (!runtime)
            return CE_E_INVALID_ARGUMENT;
        ce::engine::Command command;
        command.kind = kind;
        const ce_status_t textStatus = ReadClientText(exeText, kMaxGameSelectorBytes, command.text);
        if (textStatus != CE_OK)
            return textStatus;
        const ce::engine::Admission admission = runtime->engine->Submit(std::move(command));
        if (admission.status != CE_OK) {
            LogDebug("[CApi] %s not admitted: %s", entryPoint, ce_status_string(admission.status));
            return admission.status;
        }
        if (out)
            *out = admission.request;
        return CE_OK;
    });
}

}  // namespace
}  // namespace ce::capi

extern "C" {

ce_status_t ce_games_query(ce_runtime_t* runtime, ce_game_info_t* items, uint32_t item_size,
                           uint32_t capacity, uint32_t* count) {
    if (count)
        *count = 0;
    return ce::capi::RunGuarded("ce_games_query", [&]() -> ce_status_t {
        ce_runtime* live = ce::capi::ResolveRuntime(runtime, "ce_games_query");
        if (!live)
            return CE_E_INVALID_ARGUMENT;
        if (item_size != sizeof(ce_game_info_t) || !count || (!items && capacity != 0))
            return CE_E_INVALID_ARGUMENT;
        const std::shared_ptr<const AppConfig> cfg = live->engine->Settings().ConfigSnapshot();
        const std::vector<ce_game_info_t> games = ce::runtime::QueryDetectedAndConfiguredGames(*cfg);
        const uint32_t total = static_cast<uint32_t>(games.size());
        for (uint32_t i = 0; i < total && i < capacity; ++i)
            items[i] = games[i];
        *count = total;
        return CE_OK;
    });
}

ce_status_t ce_processes_query(ce_runtime_t* runtime, ce_game_info_t* items, uint32_t item_size,
                               uint32_t capacity, uint32_t* count) {
    if (count)
        *count = 0;
    return ce::capi::RunGuarded("ce_processes_query", [&]() -> ce_status_t {
        ce_runtime* live = ce::capi::ResolveRuntime(runtime, "ce_processes_query");
        if (!live)
            return CE_E_INVALID_ARGUMENT;
        if (item_size != sizeof(ce_game_info_t) || !count || (!items && capacity != 0))
            return CE_E_INVALID_ARGUMENT;
        const std::shared_ptr<const AppConfig> cfg = live->engine->Settings().ConfigSnapshot();
        const std::vector<ce_game_info_t> processes = ce::runtime::QueryWindowProcesses(*cfg);
        const uint32_t total = static_cast<uint32_t>(processes.size());
        for (uint32_t i = 0; i < total && i < capacity; ++i)
            items[i] = processes[i];
        *count = total;
        return CE_OK;
    });
}

ce_status_t ce_games_add_manual(ce_runtime_t* runtime, const char* exe_name_or_path, ce_request_t* out) {
    return ce::capi::SubmitGameEdit("ce_games_add_manual", runtime, ce::engine::CommandKind::AddManualGame,
                                    exe_name_or_path, out);
}

ce_status_t ce_games_remove_manual(ce_runtime_t* runtime, const char* exe_name, ce_request_t* out) {
    return ce::capi::SubmitGameEdit("ce_games_remove_manual", runtime, ce::engine::CommandKind::RemoveManualGame,
                                    exe_name, out);
}

ce_status_t ce_games_select_target(ce_runtime_t* runtime, const char* exe_name, uint32_t pid, ce_request_t* out) {
    return ce::capi::RunGuarded("ce_games_select_target", [&]() -> ce_status_t {
        if (out)
            *out = 0;
        ce_runtime* live = ce::capi::ResolveRuntime(runtime, "ce_games_select_target");
        if (!live)
            return CE_E_INVALID_ARGUMENT;
        ce::engine::Command command;
        command.kind = ce::engine::CommandKind::SelectGameTarget;
        command.targetPid = pid;
        if (exe_name && *exe_name != '\0') {
            const ce_status_t textStatus =
                ce::capi::ReadClientText(exe_name, ce::capi::kMaxGameSelectorBytes, command.text);
            if (textStatus != CE_OK)
                return textStatus;
        }
        const ce::engine::Admission admission = live->engine->Submit(std::move(command));
        if (admission.status != CE_OK) {
            LogDebug("[CApi] ce_games_select_target not admitted: %s", ce_status_string(admission.status));
            return admission.status;
        }
        if (out)
            *out = admission.request;
        return CE_OK;
    });
}

}
