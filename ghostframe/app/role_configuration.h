#pragma once

#include "common/config/config.h"

#include <memory>
#include <optional>
#include <string>

namespace ce::runtime {
class RuntimeConfigurationSession {
public:
    explicit RuntimeConfigurationSession(std::string path, uint32_t (*nowMs)() noexcept = nullptr);
    ~RuntimeConfigurationSession();
    RuntimeConfigurationSession(const RuntimeConfigurationSession&) = delete;
    RuntimeConfigurationSession& operator=(const RuntimeConfigurationSession&) = delete;
    bool IsReady() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

const AppConfig& RuntimeConfiguration();
void SetRuntimeProcessLogPath(std::string path);
std::optional<AppConfig> PollRuntimeConfiguration();
uint32_t RuntimeConfigurationWaitMs();
}
