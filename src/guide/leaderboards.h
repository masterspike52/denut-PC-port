#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "guide.h"

// The guide's leaderboard pages: the challenges' boards, as the game itself lists them.
namespace guide
{
void ListLeaderboards(); // the game's, once it has read its challenges

// For the guide, on its own thread.
std::vector<rexglue_guide::Leaderboard> Leaderboards();
rexglue_guide::LeaderboardRead Leaderboard(uint32_t id);
std::string LeaderboardScore(uint32_t id, int64_t rating);
} // namespace guide
