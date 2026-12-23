#pragma once

#include <cstdint>

#include "core/jobs.h"
#include "game/entity_strategy_townsfolk.h"
#include "game/worlds.h"

// What the files of entityStrategyTownsfolk share.

// A place on the level's 0x4730 block the townsfolk use: kind 1 is where some meet, the others are placed.
using TownsfolkSpot = LevelTownsfolkSpot;
constexpr uint32_t kSpotMeeting = 1;
constexpr int32_t kTownsfolkRecent = 3;

struct TownsfolkStrategy : BanjoActorStrategy // 368 bytes on the Xbox
{
    TownsfolkSpot* spot;           // 0xA0, the spot it uses, or null
    TownsfolkSpot* recentSpots[5]; // 0xA4, the last it used, which it leaves out for now; the first three are in use
    int32_t nextRecentSpot;        // 0xB8, which of those is next
    Vec4 spotPlace;                // 0xC0, its place at the spot, or what it's to face
    int32_t isAtSpot;              // 0xD0, set by goal flag 4: it's at the spot
    float spotSearchRadius;        // 0xD4, how far to each side it looks for spots
    float firstKindSearchRadius;   // 0xD8, the same for spots of kind 0
    float spotSearchHeight;        // 0xDC, how high in all
    float spotSearchForward;       // 0xE0, how far ahead of it that box is
    float minSpotWeight;           // 0xE4, the lowest weight a spot behind it has
    int32_t goesToFullSpots;       // 0xE8, set, it goes to spots of kind 0 that are full
    float stopDistance;            // 0xEC, how near its place it stops
    float slowDistance;            // 0xF0, and how near it slows down
    float idleChance;              // 0xF4, the chance that it idles once it's there
    int32_t idlesAtSpot;           // 0xF8, set when it will
    float thinkDelay;              // 0xFC, the time until it thinks of something else to do
    float thinkInterval;           // 0x100, how often it does
    float startChangeChance;       // 0x104, the chance of that to start from
    float changeChance;            // 0x108, that chance now
    float changeChanceStep;        // 0x10C, what each time without adds to it
    float talkChance;              // 0x110, the chance it's talking rather than a spot
    float talkRange;               // 0x114, how near someone to talk to must be
    int32_t meetingCapacity;       // 0x118, how many may meet at a spot it makes
    float attractRange;            // 0x11C, how far a meeting attracts others
    float attractedChance;         // 0x120, the chance that one attracts it
    float meetingEndChance;        // 0x124, the chance that a meeting ends when it's done talking
    float meetingWaitTime;         // 0x128, how long it waits for others at a meeting
    float meetingDelay;            // 0x12C, the time left of that, or until it starts to listen
    float maxListenDelay;          // 0x130, the longest the latter is
    float unk134;                  // 0x134, a parameter of the goal that turns it to a talker
    float meetingDistance;         // 0x138, how far from the first one there the middle of a meeting is
    float meetingRadius;           // 0x13C, how far from that middle others stand
    AssetId dialogs[6];            // 0x140, its dialogs by the kind of the region it was put in, regionKind
    int32_t dialogId;              // 0x158, the dialog's id while it talks to a player, or -1
    const Element47Entry* region; // 0x15C, the region it was put in, or null
    uint32_t regionKind;          // 0x160, that region's dialogIndex, or 4
};

constexpr int32_t kMsgTownsfolkAttract = 294;       // objMsgId_Banjo_ShowdownTown_TownsfolkAttract
constexpr int32_t kMsgTownsfolkStartTalking = 295;  // objMsgId_Banjo_ShowdownTown_TownsfolkStartTalking
constexpr int32_t kMsgTownsfolkStopTalking = 296;   // objMsgId_Banjo_ShowdownTown_TownsfolkStopTalking
constexpr int32_t kMsgTownsfolkTalkCandidate = 297; // objMsgId_Banjo_ShowdownTown_TownsfolkTalkCandidate

struct WorldMessageTownsfolkAttract : WorldMessage // 12 bytes on the Xbox
{
    const Entity* partner; // 0x04, who it was made with, or null
    TownsfolkSpot* spot;   // 0x08
};
struct WorldMessageTownsfolkStartTalking : WorldMessage // 48 bytes on the Xbox
{
    TownsfolkSpot* spot;      // 0x04
    Entity* talker;           // 0x08, who talks
    Vec4 listenerPositionSum; // 0x10, the sum of the listeners' positions
    int32_t listenerCount;    // 0x20, how many listen
};
struct WorldMessageTownsfolkStopTalking : WorldMessage // 20 bytes on the Xbox
{
    TownsfolkSpot* spot;     // 0x04
    Entity* talker;          // 0x08, who talked
    int32_t nextTalkerIndex; // 0x0C, which of the others talks next, or -1 to end the meeting
    int32_t visitedCount;    // 0x10, how many it has come by
};
struct WorldMessageTownsfolkTalkCandidate : WorldMessage // 48 bytes on the Xbox
{
    Vec4 position;           // 0x10, where whoever asks is
    float nearestDistanceSq; // 0x20, how near one must be, squared; then how near the nearest is
    Entity* asker;           // 0x24, who asks
    Entity* nearest;         // 0x28, the nearest that would talk
};

namespace entity_strategy
{
inline bool HasAgent(const Entity* entity)
{
    return entity->navigation && entity->navigation->holder && entity->navigation->holder->agent;
}
// Where a spot is used from; kinds 5 and up have no such place.
inline Vec4 SpotPoint(const TownsfolkSpot* spot)
{
    if (spot->kind < 2)
        return spot->position;
    return spot->kind < 5 ? AddScaled(spot->position, spot->halfDepth, 1.0f) : Vec4{};
}
} // namespace entity_strategy

// Whether what the spot is on, if anything, is upright and still.
bool entityStrategyTownsfolk_util_825150D0(GameWorld* world, const TownsfolkSpot* spot); // 0x825150D0
// Holds still what the spot is on, and keeps the entity from colliding with it.
void entityStrategyTownsfolk_Slot7_helper(TownsfolkSpots* spots, TownsfolkSpot* spot,
                                          Entity* entity); // 0x82514C80
// Takes a place at the meeting spot, by being who it was made with; the first one there attracts others.
int32_t entityStrategyTownsfolk_util_824967C8(TownsfolkStrategy* self, Entity* entity, TownsfolkSpot* spot,
                                              GameWorld* world, const Entity* by); // 0x824967C8
// Picks a spot to go to, of any kind but 0 with anyOther, else of kind 0. keepSpot has it keep its spot on failure.
int32_t UsesStr_actorBodyFlagId_IsStanding_helper(TownsfolkStrategy* self, Entity* entity, int32_t anyOther,
                                                  int32_t keepSpot); // 0x82496060
// Makes a meeting spot half way to the other one.
int32_t UsesStr_actorBodyFlagId_IsStanding_helper_82496228(TownsfolkStrategy* self, Entity* entity,
                                                           const Entity* other); // 0x82496228
// Goes to the spot instead of its own when that has room.
int32_t entityStrategyTownsfolk_HandleMessage_helper_824963F8(TownsfolkStrategy* self, Entity* entity,
                                                              TownsfolkSpot* spot); // 0x824963F8
// Leaves the spot, which may be null, and the actors its entity waits for; remember leaves it out for a while.
void entityStrategyTownsfolk_util_82496E38(TownsfolkStrategy* self, TownsfolkSpot* spot, Entity* entity,
                                           int32_t remember); // 0x82496E38
