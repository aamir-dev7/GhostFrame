#pragma once

#include "common/config/config.h"
#include "include/ghostframe/ghostframe.h"

#include <vector>

namespace ce::runtime {

std::vector<ce_game_info_t> QueryDetectedAndConfiguredGames(const AppConfig& config);
// Every visible top-level window process (games and desktop apps), merged with
// detected-game info where present. Used by the unified process picker.
std::vector<ce_game_info_t> QueryWindowProcesses(const AppConfig& config);
uint32_t QueryForegroundProcessPid();

}
