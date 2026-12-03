#pragma once

#include <windows.h>

#include <string>

#include "common/platform/process_identity.h"

struct AppConfig;
struct DiscoveryInfo;
struct SharedMemoryLayout;

ce::process::ProcessIdentityResult GetProcessIdentityFromPID(DWORD pid);
std::string GetProcessNameFromPID(DWORD pid);
std::string GetProcessPathFromPID(DWORD pid);
void ClearPublicationTarget();
void SetPublicationBaseConfig(const std::string& configPath, const AppConfig& baseConfig,
                              const std::string& packageDir);
void StopPublicationWarmup();
bool PublicationWarmupRunningForTesting();
void PublishResolvedConfig(SharedMemoryLayout* sharedMemory, const char* reason);
void PublishResolvedConfigForTarget(SharedMemoryLayout* sharedMemory, const std::string& targetProcessName,
                                    const char* reason);
void PublishResolvedConfigForTarget(SharedMemoryLayout* sharedMemory, const std::string& targetProcessName,
                                    const std::string& targetProcessPath, const char* reason);
bool TogglePublishedOverlayVisibility(SharedMemoryLayout* sharedMemory);
bool PopulateWhitelistCache(DiscoveryInfo* discovery, const AppConfig& config);
void ResetWhitelistCache(DiscoveryInfo* discovery);
