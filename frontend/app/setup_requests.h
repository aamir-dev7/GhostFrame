#pragma once

#include "include/ghostframe/ghostframe.hpp"
#include "frontend/app/setup_model.h"

#include <windows.h>

#include <cstdint>
#include <vector>

namespace ce::frontend {

class SetupRequests {
public:
    TraySetupState State(const ghostframe::Runtime& runtime) const;

    void Command(ghostframe::Runtime& runtime, TrayCommand command);

    bool Completed(ghostframe::Runtime& runtime, uint64_t request, ce_status_t status, const char* message);

    void OnReady(ghostframe::Runtime& runtime);

private:
    struct Pending {
        uint64_t request = 0;
        TrayCommand command = TrayCommand::ToggleService;
    };

    bool Start(ghostframe::Runtime& runtime, int32_t action, TrayCommand command);
    bool StartupBusy() const;

    std::vector<Pending> pending_;
};

}
