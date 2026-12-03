#pragma once

#include "ghostframe/diagnostics/logger_ring_source.h"
#include "common/config/config.h"

namespace ce::role {
struct RoleContext;
}

int LoggerProcessMain(const AppConfig& config);

namespace logger_service {
int RunLoggerWithRings(ce::role::RoleContext& context, const AppConfig& config, LoggerRingSource& rings);
}
