#include "game/world_info.h"

#include "game/profiles.h"

const WorldInfo g_worldInfo[kWorldInfoCount] = {
    {"null", 0, 0, 0x00, 0x00, 0x00},
    {"showdowntown", 300, 900, 0x00, 0x5E, 0xED},
    {"nuttyacres", 100, 200, 0x3D, 0x5D, 0xEC},
    {"cpu", 100, 200, 0x3B, 0x5C, 0xEB},
    {"banjoland", 100, 200, 0x3A, 0x5B, 0xEA},
    {"worldofsport", 100, 200, 0x42, 0x61, 0xF0},
    {"terrorium", 100, 200, 0x3F, 0x60, 0xEF},
    {"spiralmountain", 0, 0, 0x3E, 0x5F, 0xEE},
    {"carpark", 0, 0, 0x00, 0x00, 0x0C},
};

// Read by the player save code and Player_IsProgressFlagSet; entry 0 is unused.
const uint32_t kProgressSetSizes[6] = {0, 6, 8, 72, 32, 32}; // 0x82102070

namespace
{
// The collectable's bit in a profile's collectedNotes: each world's follow those of the worlds before it.
uint32_t CollectableBit(int32_t index, int32_t world)
{
    uint32_t first = 0;
    for (int32_t i = 1; i < world; ++i)
        first += g_worldInfo[i].collectableCount;
    return first + index - 1;
}
} // namespace

// 0x824ABED0
bool Collectable_util_824ABED0(const Profile* profile, int32_t kind, int32_t index, int32_t world)
{
    if (!world || kind != 1)
        return false;
    const uint32_t bit = CollectableBit(index, world);
    return (profile->collectedNotes->data[bit >> 3] & (1 << (bit & 7))) != 0;
}

// 0x824ABF48
void PhysicsObject_HandleImpact_helper_824ABF48(Profile* profile, int32_t kind, int32_t index, int32_t world,
                                                int32_t notes)
{
    constexpr int32_t kFirstWorld = 1;
    constexpr uint32_t kAchievementAllFirstWorldNotes = 37;
    if (!world || Collectable_util_824ABED0(profile, kind, index, world) || kind != 1)
        return;
    const uint32_t bit = CollectableBit(index, world);
    profile->collectedNotes->data[bit >> 3] |= static_cast<uint8_t>(1 << (bit & 7));
    Player_AddNotes(profile, notes, world, 0);
    if (world == kFirstWorld && BitArray_IsRangeSet(profile->collectedNotes, 0, 300))
        Player_AwardAchievement(profile, kAchievementAllFirstWorldNotes);
}
