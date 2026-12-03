#pragma once

#include "common/platform/raii_helpers.h"
#include <string>

struct AppConfig;

namespace ce::startup_launch {

inline constexpr bool kCreationOnlyRoleDormant = true;

enum class Object { Role, Ready, Gate, Active, ResumeRequested, Detach, Detached };
std::wstring ObjectName(Object object, DWORD pid);
bool IsLaunchHost(const std::string& name);
bool IsDesktopShell(const std::string& name);

enum class CreatorScope { Auto, Storefronts, Off };
CreatorScope ParseCreatorScope(const std::string& value);
bool HostInCreatorScope(const std::string& name, CreatorScope scope);

enum class ChildKind { Passthrough, GameTarget, LaunchHost };
ChildKind ClassifyChild(const AppConfig& config, const std::string& name,
                        const std::string& processPath = {});
bool CanHostCreationHook(HANDLE process);
bool HasRole(DWORD pid);

class Gate {
public:
    explicit Gate(HANDLE mutex, DWORD timeout = 5000);
    ~Gate();
    Gate(const Gate&) = delete;
    Gate& operator=(const Gate&) = delete;
    bool Acquired() const { return acquired_; }
    void Release();
private:
    HANDLE mutex_;
    bool acquired_;
};

bool WaitForCreator(DWORD childPid, DWORD timeout = 5000);

}
