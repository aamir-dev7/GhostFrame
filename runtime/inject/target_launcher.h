#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "common/config/config.h"

namespace ce::runtime {

enum class LaunchKind : uint8_t {
    Launcher,
    Game,
};

enum class LaunchInjection : uint8_t {
    None,
    EarlyApc,
    Fallback,
    Failed,
};

struct LaunchResult {
    bool started = false;
    uint32_t processId = 0;
    uint32_t error = 0;
    LaunchKind kind = LaunchKind::Launcher;
    LaunchInjection injection = LaunchInjection::None;
};

class TargetInjector {
public:
    virtual ~TargetInjector() = default;

    virtual bool InjectEarly(uint32_t processId, void* suspendedMainThread) = 0;

    virtual bool InjectResumed(uint32_t processId, const std::string& fileName) = 0;
};

class TargetLauncher {
public:
    TargetLauncher(const AppConfig& snapshot, std::wstring packageDir);
    explicit TargetLauncher(std::unique_ptr<TargetInjector> injector);
    ~TargetLauncher();

    TargetLauncher(const TargetLauncher&) = delete;
    TargetLauncher& operator=(const TargetLauncher&) = delete;

    LaunchResult Launch(std::string_view commandLine);

private:
    std::unique_ptr<TargetInjector> injector_;
};

}
