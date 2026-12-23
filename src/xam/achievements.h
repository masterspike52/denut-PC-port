#pragma once

#include <cstdint>
#include <string>

namespace xam
{
constexpr uint32_t kAchievementCount = 60;
constexpr uint32_t kOwnAchievementCount = 50; // the rest came with the DLC

struct AchievementInfo
{
    uint32_t score;
    const char16_t* name;
    const char16_t* earned; // what the player did
    const char16_t* howTo;
};
const AchievementInfo* FindAchievement(uint32_t id); // null for one the game hasn't got

std::string AchievementImage(uint32_t id); // the path of the PNG file denut_install takes from the DLC package
} // namespace xam
