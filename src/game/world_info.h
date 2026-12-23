#pragma once

#include <cstdint>

// One record per world; index 0 is "null".
struct WorldInfo
{
    const char* name;
    uint16_t collectableCount;  // 0x04
    uint16_t noteCount;         // 0x06
    uint32_t jiggiesWonCounter; // 0x08
    uint32_t notesCounter;      // 0x0C
    uint32_t playTimeCounter;   // 0x10
};

constexpr int kWorldInfoCount = 9;

extern const WorldInfo g_worldInfo[kWorldInfoCount]; // 0x82101900
extern const uint32_t kProgressSetSizes[6];

struct Profile;
// 0x824ABED0. Whether the profile has the world's kind 1 collectable with the 1-based index; each world's bits
// follow those of the worlds before it, by g_worldInfo's collectableCount.
bool Collectable_util_824ABED0(const Profile* profile, int32_t kind, int32_t index, int32_t world);
// Gives the profile the world's kind 1 collectable and its notes unless it has it; the first world's last gives
// achievement 37 too.
void PhysicsObject_HandleImpact_helper_824ABF48(Profile* profile, int32_t kind, int32_t index, int32_t world,
                                                int32_t notes); // 0x824ABF48
