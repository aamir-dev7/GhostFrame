#pragma once

#include <string>

struct AppConfig;
struct SharedMemoryLayout;

void UpdateSharedMemoryFromConfig(SharedMemoryLayout* sharedMemory, const AppConfig& config,
                                  const std::string& packageDir);
void UpdateSharedMemoryFromConfig(SharedMemoryLayout* sharedMemory, const AppConfig& config);
