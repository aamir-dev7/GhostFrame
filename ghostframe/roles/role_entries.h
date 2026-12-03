#pragma once

#include "common/ipc/role_context.h"

#include <cstdint>
#include <string>
#include <vector>

struct AppConfig;

namespace ce::role {
int RunInjectRole(RoleContext& context, const AppConfig& config);
int RunMediaRole(RoleContext& context, const AppConfig& config);
int RunLoggerRole(RoleContext& context, const AppConfig& config);

struct RecoveredRecording {
    std::wstring output;
    int64_t endUs = 0;
};

std::vector<RecoveredRecording> RecoverInterruptedRecordings(const std::wstring& packageDir,
                                                             const volatile long* cancel);

int RunClientHelperLaunch();
}
