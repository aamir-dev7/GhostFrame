#pragma once

#include "common/ipc/process_ipc.h"

#include <cstdint>
#include <memory>

namespace ce::role {
struct InMemoryChannelPair {
    std::unique_ptr<HelperClient> host;
    std::unique_ptr<RoleChannel> role;
};

InMemoryChannelPair MakeInMemoryChannel(ProcessMode role, uint32_t controllerPid);
}
