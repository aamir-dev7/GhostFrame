#pragma once

#include <optional>

namespace ce::role_host {

std::optional<int> TryRun(const char* commandLine);

std::optional<int> TryRunForClient();

}
