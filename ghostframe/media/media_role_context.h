#pragma once

#include <windows.h>

#include <atomic>
#include <string>

namespace ce::media_role {

struct RolePaths {
    std::string configPath;
    std::string mediaCacheDir;
};

RolePaths DeriveRolePaths(const std::wstring& packageDir, const std::string& configPathArgument);

bool WaitForPollOrStop(HANDLE stop, DWORD ms);

bool AllowsProcessTuning(bool processTuning, std::atomic<bool>& loggedRefusal);

void ReleaseRoleOwnedHandles(void*& resultSlotHandle, void*& latencyChannelHandle);

}
