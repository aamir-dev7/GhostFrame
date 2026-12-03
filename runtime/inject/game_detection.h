#pragma once

#include "common/config/config.h"
#include "include/ghostframe/ghostframe.h"

#include <vector>

namespace ce::runtime {

std::vector<ce_game_info_t> QueryDetectedAndConfiguredGames(const AppConfig& config);
uint32_t QueryForegroundProcessPid();

}
