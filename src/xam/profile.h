#pragma once

#include <cstdint>

// The parts of user\profile.json that only src/xam uses; xam.h has the rest.
namespace xam
{
bool HasAchievement(uint32_t user, uint32_t id);
// Remembers it in the profile's file; false when the player had it already.
bool EarnAchievement(uint32_t user, uint32_t id);
} // namespace xam
