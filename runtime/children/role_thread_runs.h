#pragma once

#include "runtime/children/child_process_lifecycle.h"
#include "runtime/children/host_children.h"

#include <windows.h>

#include <memory>
#include <string>
#include <vector>

namespace ce::runtime::detail {
class RoleThreadRuns {
public:
    RoleThreadRuns(std::string configPath, ThreadRoleSetup setup);
    ~RoleThreadRuns();
    RoleThreadRuns(const RoleThreadRuns&) = delete;
    RoleThreadRuns& operator=(const RoleThreadRuns&) = delete;

    struct Spawned {
        ChildToken token = 0;
        std::unique_ptr<ce::role::HelperClient> host;
    };
    Spawned Spawn(ChildRole role, void* resultSlot);
    bool Owns(ChildToken token) const;
    void RequestStop(ChildToken token) const;
    uint32_t ExitCode(ChildToken token) const;
    void Release(ChildToken token);

private:
    struct Run;
    static DWORD WINAPI RunRoleThread(LPVOID parameter);
    Run* Find(ChildToken token) const;

    std::string configPath_;
    ThreadRoleSetup setup_;
    std::vector<std::unique_ptr<Run>> runs_;
};
}
