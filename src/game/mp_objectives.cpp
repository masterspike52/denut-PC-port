#include "game/mp_objectives.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <map>

#include "core/array.h"
#include "core/asset_id.h"
#include "core/bit_stream.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/system_clock.h"
#include "core/vector_constants.h"
#include "game/achievements.h"
#include "game/actor_drone.h"
#include "game/anim_events.h"
#include "game/app.h"
#include "game/audio.h"
#include "game/audio_main.h"
#include "game/camera.h"
#include "game/chal_score_time.h"
#include "game/challenges.h"
#include "game/common_shop.h"
#include "game/draw_context.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/game_callback3.h"
#include "game/hud_indicators.h"
#include "game/info_point_display.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/live_challenges.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/mp_level_game.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/net_game_fields.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/party_slave.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/replay_saving.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kRecordEnd = 0;
constexpr int32_t kRecordStart = 1;
constexpr int32_t kRecordLinks = 2;
constexpr uint16_t kElementType23 = 23;
constexpr uint32_t kRegionExcluded = 0x4000;
constexpr uint32_t kScriptConditionKind20 = 16;

using Objective = MatchObjective;
using Group = ObjectiveGroup;
using Record = ChallengeGameRecord;
using WorldObject7FC = WorldEntityObject;

// The Xbox's arrays of pointers have 4-byte elements.
constexpr uint16_t kPointerSize = sizeof(void*);

// A record's fields past its 16-byte header, by Xbox offset.
float Float(const Record* record, uint32_t offset)
{
    return *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(record) + offset);
}
int32_t Word(const Record* record, uint32_t offset)
{
    return *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(record) + offset);
}
const void* At(const Record* record, uint32_t offset)
{
    return reinterpret_cast<const uint8_t*>(record) + offset;
}
int32_t Name(const Record* record, uint32_t offset)
{
    return WorldChallenges_FindSortedName_wrapper(static_cast<const char*>(At(record, offset)));
}

const Record* NextRecord(const Record* record)
{
    return reinterpret_cast<const Record*>(reinterpret_cast<const uint8_t*>(record) + record->size);
}

// The next record after this one that makes an objective of the group; null at the end.
const Record* NextObjectiveRecord(const Record* record, int32_t group)
{
    for (record = NextRecord(record); record && record->type != kRecordEnd; record = NextRecord(record))
    {
        if (record->type != kRecordStart && record->type != kRecordLinks && record->groupId == group)
            return record;
    }
    return nullptr;
}

HudIndicatorSet* CreateSet(const Objective* objective)
{
    return HudIndicators_CreateSet(&objective->world->level->indicators, 0);
}

Array* Collect(GameWorld* world, uint32_t mask, uint32_t flags, uint32_t capacity)
{
    Array* objects = Array_Create(kPointerSize, capacity);
    FnTable82100A40_shared_82549A38(world, mask, &objects, flags);
    return objects;
}

// The world's objects with any of the flags whose gameRef is clear or the mask, unless there's no mask.
Array* CollectExact(GameWorld* world, uint32_t mask, uint32_t flags)
{
    Array* objects = Array_Create(kPointerSize, 10);
    for (auto* it = InlineArray_Begin<WorldObjectEntry>(world->objects);
         it < InlineArray_End<WorldObjectEntry>(world->objects); ++it)
    {
        WorldEntityObject* const object = it->object;
        if ((object->typeBits & flags) && (!mask || !object->gameRef || object->gameRef == mask))
            *static_cast<WorldEntityObject**>(Array_Push(&objects)) = object;
    }
    return objects;
}

// The world object whose elementId is the id, or null.
Entity* FindByElement(GameWorld* world, uint16_t id)
{
    for (auto* it = InlineArray_Begin<WorldObjectEntry>(world->objects);
         it < InlineArray_End<WorldObjectEntry>(world->objects); ++it)
    {
        if (it->object->elementId == id)
            return reinterpret_cast<Entity*>(it->object);
    }
    return nullptr;
}

// The region with the id that isn't flagged out, or null.
LevelShape* FindRegion(GameWorld* world, uint16_t id)
{
    for (LevelShape* shape = world->levelShapes.begin; shape < world->levelShapes.end; ++shape)
    {
        if (shape->id == id && !(shape->flags & kRegionExcluded))
            return shape;
    }
    return nullptr;
}

RegionWalls* RegionTexture(GameWorld* world, int32_t id, int32_t wanted)
{
    if (!wanted)
        return nullptr;
    LevelShape* const region = FindRegion(world, static_cast<uint16_t>(id));
    return region ? UsesStr_regiontexture_82543450(world, region) : nullptr;
}

// Lets the region texture go; it removes itself.
void ReleaseTexture(RegionWalls*& texture)
{
    if (!texture)
        return;
    texture->isStopped = 1;
    texture = nullptr;
}

// The region with the id whatever its flags, or null.
const LevelShape* FindShape(const GameWorld* world, int32_t id)
{
    for (const LevelShape* shape = world->levelShapes.begin; shape < world->levelShapes.end; ++shape)
    {
        if (shape->id == static_cast<uint16_t>(id))
            return shape;
    }
    return nullptr;
}

// Each local player, as Session_GetLocalPlayerInSlot gives them.
template <typename Fn>
void ForLocalPlayers(Fn fn)
{
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
            fn(player);
    }
}

// The player's team, the index a score pair goes in.
int32_t Team(const Objective* objective, Profile* player)
{
    return objective->world->level->players[Session_LookupPlayerValue(player)].side;
}

// An array of pointers, first and one past the last.
template <typename T>
T** Begin(const Array* array)
{
    return reinterpret_cast<T**>(array->begin);
}
template <typename T>
T** End(const Array* array)
{
    return reinterpret_cast<T**>(array->end);
}

// Fills the point from its type 22 element and the object at it, as setups 1 and 3 do.
void FillPoint(GameWorld* world, ObjectivePoint* point, uint16_t id, int32_t selector)
{
    const LevelElementLists* const lists = world->elementLists;
    Entity* const entity = FindByElement(world, id);
    Vec4 position;
    float angles[3];
    Common_util_823936E0(lists, id, &position);
    Common_util_82393740(lists, id, angles);
    const auto* const element = static_cast<const LevelElement22*>(LevelElements_FindById(lists, id));
    FnTable82100A40_shared_823D4C58(point, element->gateShape, &position, angles, element->halfWidth, element->halfHeight,
                                    element->speedLimit, entity, element->pointKind, selector, id);
}

// Makes the asset's block at the type 23 element and a vehicle around it, as setups 2 and 8 do.
VehicleBlock* SpawnBlock(GameWorld* world, const LevelElement23* element, const AssetId* asset,
                                 uint32_t mask)
{
    VehicleBlock* const block = VehicleBlock_CreateFromAsset(asset, nullptr, world, 0, 0);
    if (!block)
        return nullptr;
    const Vec4 position{element->position[0], element->position[1], element->position[2], 0.0f};
    const Vec4 rotation = Quat_Normalize(Quat_FromEuler(element->anglesAndScale));
    SingleBlockSpawner spawn(world, &position, &rotation);
    spawn.block = block;
    spawn.turn = 0;
    spawn.isRaised = 1;
    spawn.gameRef = static_cast<int32_t>(mask);
    spawn.staysAfterGame = element->staysAfterGame != 0;
    spawn.typeBits = static_cast<int32_t>(element->typeBits);
    FnTable82100A40_util_8254CD78(&spawn);
    return block;
}

// Each type 23 element with the mask whose block passes the test, made into a vehicle; null without one.
template <typename Test>
Array* SpawnBlocks(GameWorld* world, uint32_t mask, Test test)
{
    const LevelElementLists* const lists = world->elementLists;
    uint32_t count = 0;
    for (uint16_t id = LevelElements_FindIdByType(lists, kElementType23, true, mask, false); id;
         id = LevelElements_FindNextIdByType(lists, id, kElementType23, true, mask))
        ++count;
    if (!count)
        return nullptr;
    Array* blocks = Array_Create(kPointerSize, count);
    for (uint16_t id = LevelElements_FindIdByType(lists, kElementType23, true, mask, false); id;
         id = LevelElements_FindNextIdByType(lists, id, kElementType23, true, mask))
    {
        const auto* const element = static_cast<const LevelElement23*>(LevelElements_FindById(lists, id));
        if (!element->onlyOnRequest || !element->blockAsset)
            continue;
        const AssetId* const asset = test(element);
        if (!asset)
            continue;
        if (VehicleBlock* const block = SpawnBlock(world, element, asset, mask))
            *static_cast<VehicleBlock**>(Array_Push(&blocks)) = block;
    }
    return blocks;
}

// The objective kinds' own fields, at their Xbox offsets from 0x80.
struct Objective0 : Objective
{
    int32_t region; // 0x80, a region id
    RegionWalls* regionTexture; // 0x84, its region's texture, or null
    int32_t scorePerObject;    // 0x88
    int32_t targetCount;       // 0x8C
    int32_t objectsLeft;       // 0x90
    int32_t secondObjectsLeft; // 0x94
    int32_t objectIndicator;   // 0x98, a name id
    int32_t regionIndicator;   // 0x9C, another
    Array* objects;            // 0xA0, the objects with flag 0x2000
    Array* secondObjects;      // 0xA4, those with 0x4000
};
// Kind 1's points, in one block with them.
struct Objective1Points
{
    ObjectivePoint* data;
    int32_t count;
};
// Kind 1's state per player value, 64 bytes from 0xC0 on the Xbox.
struct Objective1Entry
{
    Vec4 lastPosition;       // 0x00, the position at the last update
    uint8_t hasLastPosition; // 0x10, set once lastPosition holds one
    uint8_t unk11[3];
    int32_t pointsPassed; // 0x14, the points passed
    float progress;       // 0x18, how far it is from the last point toward the next, 0 to 1
    int32_t pointsScored; // 0x1C, the points scored
    float timeLeft;       // 0x20, the time left once all are passed; -1 before
    int32_t result;       // 0x24, what the update gives once timeLeft runs out
    uint8_t wasUpdated;   // 0x28, set by each update
    uint8_t isTimeUp;     // 0x29, set once Unreferenced_helper_823E58F0 ran for it
    uint8_t unk2A[2];
    int32_t holdsLevelTime; // 0x2C, set while it holds the level's clockHolds up
    float unk30;            // 0x30, its ride's everHitByWeldarsBreath once it's finished in the carpark games
    uint8_t unk34[0xC];
};
struct Objective1 : Objective
{
    WorldPath* path;          // 0x80, the path of the record's group
    Objective1Points* points; // 0x84, its points, made by FnTable82100A40_1_helper
    float margin;               // 0x88, the margin the point tests allow
    int32_t testsPreviousPoint; // 0x8C, with it a type 1 point's test also takes the point before
    int32_t scorePerPoint;      // 0x90, the score per point
    int32_t pointIndicator;     // 0x94, the indicator type the points show
    int32_t wasStarted;         // 0x98, set by the start
    int32_t hidesUntilStart;    // 0x9C, with it the start shows the first three points
    int32_t hidesAllPoints;     // 0xA0, with this and hidesUntilStart clear only the points from the fourth are hidden
    float timeAfterDone;        // 0xA4, the time a player gets once done
    int32_t laps;               // 0xA8, the laps
    int32_t resetsPoints;       // 0xAC, with it the end of the time puts the points back to state 0
    int32_t usesSpeedGates;     // 0xB0, with it the speed dial shows and a gate's minSpeed is a speed to reach
    int32_t pointsToPass;       // 0xB4, the points to pass: count times laps, plus 1 over more than one lap
    Array* objects;             // 0xB8, the objects with flag 0x1000000
    int32_t objectIndicator;    // 0xBC, a name id
    Objective1Entry players[8]; // 0xC0
};
struct Objective2 : Objective
{
    Entity* targetVehicle;      // 0x80, the vehicle the blueprint makes, the shape to match
    int32_t isTargetPrepared;   // 0x84, set once Common_util_823A5D68 and 823A5D18 have run on targetVehicle
    int32_t points;             // 0x88, the points a value is worth
    int32_t region;             // 0x8C, the region id
    RegionWalls* regionTexture; // 0x90, its region's texture, or null
    Array* blocks;              // 0x94, the blocks the type 23 elements made
    int32_t blockIndicator;     // 0x98, the indicator type for them
    int32_t counts[8];          // 0x9C, per player value: cleared by the setup
};
// An object kind 3 follows, 48 bytes on the Xbox.
struct Objective3Entry
{
    Vec4 lastPosition;       // 0x00, its position at the last update, once hasLastPosition is set
    uint8_t hasLastPosition; // 0x10
    uint8_t unk11[3];
    WorldObject7FC* object; // 0x14
    int32_t passedGate;     // 0x18, set once it's gone through the gate; from the setup without one
    float slowTime;         // 0x1C, a time that rises while it's slow and falls while it's fast
    float scoreTime;        // 0x20, the time the scoring updates add up; slow ones measured across clear it
};
// A player's part of kind 3, 16 bytes on the Xbox.
struct Objective3Player
{
    Entity* heldEntity;    // 0x00, the entity, while locksInput's count and the level's flags are raised for it
    float score;           // 0x04, the score
    int32_t hasLeftRegion; // 0x08, set once an object is out of the region; from then on each one scores
    float waitTime;        // 0x0C, the time left before the next update counts
};
struct Objective3 : Objective
{
    int32_t region;                  // 0x80, the region id
    int32_t scoreRegion;             // 0x84, the id of the regions whose amount scores, or 0 to score the speed
    int32_t marksRegion;             // 0x88, set to mark the region with a texture
    int32_t showsHolograms;          // 0x8C, set to mark scoreRegion's regions with holograms of their amount
    int32_t texturesScoreRegions;    // 0x90, set to mark scoreRegion's regions with textures
    RegionWalls* regionTexture;      // 0x94, the region's texture, or null
    HologramEffect* holograms[32];   // 0x98, scoreRegion's holograms
    int32_t hologramCount;           // 0x118, how many holograms holds
    InlineArray scoredRegions;       // 0x11C, the regions an object scored in
    InlineArray scoreRegionTextures; // 0x130, scoreRegion's textures
    ObjectivePoint* gate;            // 0x144, the gate, or null
    int32_t gateIndicator;           // 0x148, the gate's indicator type
    Array* objects;                  // 0x14C, Objective3Entry each, or null
    float scoreWait;                 // 0x150, the time to wait after scoring, or 0
    float targetScore;               // 0x154, the score that completes it
    uint8_t unk158[4];
    int32_t locksInput;     // 0x15C, set to raise the entity's body->noInputCount
    int32_t isInputLocked;  // 0x160, set while it's raised
    int32_t unk164;         // 0x164, set to also call Unreferenced_shared_824FF118
    int32_t keepsGateShown; // 0x168, set to leave the gate's object shown
    float slowTimeLimit;    // 0x16C, the time an object's slowTime must pass
    float fastSpeed;        // 0x170, the speed that's fast
    float fastSpeedAcross;  // 0x174, the speed across that's fast
    uint8_t needsRide;      // 0x178, set to fail a player that isn't in a ride
    uint8_t unk179[3];
    Objective3Player players[8]; // 0x17C, per player value
};
// An object kind 4 follows, 68 bytes on the Xbox.
struct Objective4Entry
{
    WorldObject7FC* object;    // 0x00, null once removed
    uint8_t isCounted[8];      // 0x04, per player value: set while it counts for them
    uint8_t countedForGood[8]; // 0x0C, per player value: set once it's counted for good
    uint8_t isScored[8];       // 0x14, per player value: isCounted as the update leaves it, which scores
    int32_t points[8];         // 0x1C, per player value: its points
    int32_t collector;         // 0x3C, the player value that collected it, or -1
    uint32_t outsideSince;     // 0x40, online: the millisecond time it was first seen out of the region, or 0
};
struct Objective4 : Objective
{
    uint8_t countsInside;         // 0x80, set when objects count inside the region, clear when outside
    uint8_t unk81[3];
    int32_t region;             // 0x84, the region id
    RegionWalls* regionTexture; // 0x88, offline: the region's texture, or null
    InlineArray entries;        // 0x8C, Objective4Entry each
    struct
    {
        int32_t count;  // 0x00, the objects counted
        int32_t points; // 0x04, their points
    } totals[8];                // 0xA0, per player value
    int32_t pointsBySide[8][2]; // 0xE0, per player value, in a team game with side: points by side
    int32_t targetCount;        // 0x120, the count that completes it, or 0
    int32_t pointlessCount;     // 0x124, the objects done without counting
    int32_t failCount;          // 0x128, the pointlessCount that fails it, or 0
    int32_t pointsEach;         // 0x12C, each object's points, or -1 for its own
    uint8_t needsSlow;          // 0x130, set to only count objects at slowSpeed's speed or under
    uint8_t unk131[3];
    float slowSpeed;          // 0x134
    int32_t countsOnce;       // 0x138, set to count each object once
    int32_t objectsVanish;    // 0x13C
    int32_t objectIndicator;  // 0x140, the objects' indicator type
    int32_t regionIndicator;  // 0x144, the region's indicator type
    uint8_t glowsWhenCounted; // 0x148, set to make a counted object glow glowColour
    uint8_t unk149[3];
    int32_t glowColour;      // 0x14C
    int32_t marksRegion;     // 0x150, set to mark the region with a texture
    char countedEffect[32];  // 0x154, the name Common_util_823A8DB8 gets on the avatar's model as an object counts
    float dialogDistance;    // 0x174, the distance dialog plays within, or 0
    uint32_t dialog;         // 0x178, a dialog
    int32_t wasDialogPlayed; // 0x17C, set once it's played
    int32_t side;            // 0x180, the side, or -1
    uint8_t tintsAvatar;     // 0x184, online: tint the region's avatar the side's colour
    uint8_t tintsObjects;    // 0x185, online: tint the objects their player's colour
    uint8_t sideOnly;        // 0x186, online: only count for players on side
    uint8_t creatorOnly;     // 0x187, online: only count for the object's creator or their side
    uint8_t usesSideState;   // 0x188, online: the side state decides who an object counts for
    uint8_t objectsReturn;   // 0x189
};
struct Objective5 : Objective
{
    int32_t targetCount;    // 0x80, the count that completes it
    int32_t countedFlag;    // 0x84, which of the ride's hasSpun flags counts; 1 and 2 only run its spinTimeLeft
    int32_t pointsPerCount; // 0x88, the points per count
    int32_t counts[8];      // 0x8C, per player value: the count
};
struct Objective6 : Objective
{
    Array* objects;          // 0x80, the objects with flag 0x10 or 0x20
    int32_t pointsEach;      // 0x84, the points each, or -1 for what the object says
    int32_t targetCount;     // 0x88, how many must go, or -1 for never; 0 takes the list's count at the start
    int32_t objectIndicator; // 0x8C, a name id
    int32_t goneCount;       // 0x90, how many have gone
    int32_t score;           // 0x94, their points added up
    int32_t showsPoints;     // 0x98, set to pop the points up
};
// An object kind 7 watches and its height when the setup ran, 8 bytes on the Xbox.
struct Objective7Entry
{
    WorldObject7FC* object; // 0x00
    float startHeight;      // 0x04
};
struct Objective7 : Objective
{
    InlineArray firstObjects;  // 0x80, Objective7Entry each, for the first side: the objects with flag 0x100
    InlineArray secondObjects; // 0x94, likewise for the second side, with flag 0x200
    float targetHeight;        // 0xA8, the height each must reach
    float highest;             // 0xAC, the highest the first side's reached at the last update
    int32_t objectIndicator;   // 0xB0, the indicator type
};
struct Objective8 : Objective
{
    Array* blocks;          // 0x80, the blocks it made vehicles around
    int32_t vehicleAsset;   // 0x84, the asset of the vehicle they go on
    int32_t pointsEach;     // 0x88, the points each
    int32_t blockIndicator; // 0x8C, a name id
    int32_t attachedCount;  // 0x90, how many are on one
    int32_t blockCount;     // 0x94, how many blocks
};
struct Objective9 : Objective
{
    Array* objects;          // 0x80, the objects with flag 0x4 or 0x8
    int32_t pointsEach;      // 0x84, the points each, or -1 for what the object says
    int32_t objectIndicator; // 0x88, a name id
    int32_t stateCount;      // 0x8C, how many are in the state that counts
    int32_t targetCount;     // 0x90, how many must be, or 0 for never
    int32_t score;           // 0x94, their points added up
    int32_t countsStateZero; // 0x98, set to count interact state 0 instead of 1
    int32_t passesWhenDone;  // 0x9C, clear to fail once enough are
    int32_t keepsObjects;    // 0xA0, set to keep the objects and count them afresh each update
};
struct Objective10 : Objective
{
    AssetId blockAsset;     // 0x80, the block asset counted
    int32_t blockCount;     // 0x84, how many the player's ride has
    int32_t targetCount;    // 0x88, the count that completes it
    int32_t pointsPerBlock; // 0x8C, the points per block
};
// An object kind 11 watches, 8 bytes on the Xbox.
struct Objective11Entry
{
    WorldEntityObject* object; // 0x00
    int32_t isMarked;          // 0x04
};
struct Objective11 : Objective
{
    Array* objects;          // 0x80, the objects with flag 0x400
    Array* secondObjects;    // 0x84, those with 0x800 but not 0x400
    float downHealth;        // 0x88, the health at which an object is down
    int32_t passesWhenDone;  // 0x8C, clear to fail once all are down
    int32_t objectIndicator; // 0x90, a name id
    AssetId badgeTexture;    // 0x94, the badge texture, or 0 for none
    int32_t unk98;
    int32_t healthLeft; // 0x9C, the health left over downHealth in thousandths, the score
};
struct Objective12 : Objective
{
    int32_t needsFast;      // 0x80
    int32_t passesWhenDone; // 0x84
    int32_t endsAtOnce;     // 0x88
    float speedLimit;       // 0x8C, the speed in miles an hour
    struct
    {
        int32_t metFirstHalf; // 0x00, set once the first half is met
        int32_t followsRide;  // 0x04, set while it follows a ride
        float timeAtSpeed;    // 0x08, the time at speed
        uint8_t unk0C[4];
        Vec4 ridePosition; // 0x10, the ride's position last frame
    } players[8]; // 0x90, per player value
};
struct Objective13 : Objective
{
    int32_t exemptsPlayers; // 0x80
    int32_t exemptsOthers;  // 0x84
    int32_t wasInRide[8];   // 0x88
};
struct Objective14 : Objective
{
    Array* objects; // 0x80, the objects with flag 0x40
};
struct Objective15 : Objective
{
    int32_t dialogId;  // 0x80, the dialog playing, or -1
    AssetId dialog;    // 0x84, the dialog to queue, or 0
    int32_t endResult; // 0x88, what its end gives: 1 done, 0 failed, others neither
    float delay;       // 0x8C, the time before it's queued
    int32_t isOver;    // 0x90, set once it's over
    int32_t result;    // 0x94, what it gave
};
struct Objective16 : Objective
{
    uint32_t elementGroups; // 0x80, the level element groups
    int32_t addsGroups;     // 0x84, set: the groups are added at the start and removed at the end; clear the reverse
    int32_t isPass;         // 0x88, set: done, clear: failed
    int32_t undoesAtEnd;    // 0x8C, while set the end undoes the start
};
struct Objective17 : Objective
{
    int32_t wasOutOfRide[8]; // 0x80
};
struct Objective18 : Objective
{
    int32_t unk80;
    int32_t unk84;
    float unk88;
    float unk8C;
    int32_t objectType; // 0x90, an object type
    int32_t unk94;
    int32_t isPass; // 0x98
};
struct Objective19 : Objective
{
    float targetTime;            // 0x80
    float targetDistance;        // 0x84
    int32_t passesWhenDone;      // 0x88
    float timesAndDistances[16]; // 0x8C
};
struct Objective20 : Objective
{
    ScriptCondition condition; // 0x80, type 16; its firstArg is an object type
    int32_t objectIndicator;   // 0x9C, a name id
    ScriptCondition* queuedCondition; // the start's queued copy; the Xbox keeps it over condition's fourthArg, at 0x98
};
struct Objective21 : Objective
{
    int32_t elementGroups;    // 0x80, the groups it hands the level's game as its gameRef
    int32_t resetsGroups;     // 0x84, set to reset the level's groups first
    int32_t holdsWorldGroups; // 0x88, set while it holds the world's groups lowered
    uint8_t unk8C[4];
    int32_t holdsTransition;   // 0x90, set while its transition is begun and not yet let go
    int32_t wasGameSetUp;      // 0x94, set once the level's game is set up again
    int32_t isCountdownDone;   // 0x98, set by the countdown's callback
    int32_t wasCountdownShown; // 0x9C, set once the countdown is shown after the dialog
    int32_t wasDialogQueued;   // 0xA0, set once the dialog is queued
    int32_t dialogId;          // 0xA4, the queued dialog's id, -1 once it ends
    uint32_t dialog;           // 0xA8, the dialog to queue, or 0 for the countdown at once
};
struct Objective22 : Objective
{
    int32_t region;          // 0x80, a region id
    int32_t regionIndicator; // 0x84, a name id
    float targetTotal;       // 0x88, how much must be added up
    RegionWalls* regionTexture; // 0x8C, the region's texture, or null
    float totals[8]; // 0x90, per player value: the ride's skidLength added up in the region
};
// A vehicle kind 23 watches, 8 bytes on the Xbox.
struct Objective23Entry
{
    Entity* vehicle;    // 0x00
    uint8_t isInRegion; // 0x04, set while it's in the region
};
struct Objective23 : Objective
{
    int32_t region;             // 0x80, a region id
    RegionWalls* regionTexture; // 0x84, its region's texture, or null
    InlineArray vehicles;       // 0x88, Objective23Entry each
};
// A point of kind 24's path, 32 bytes on the Xbox, from a chain of elements.
struct Objective24Point
{
    Vec4 position;         // 0x00, its element's position
    int32_t secondsToNext; // 0x10, the seconds to the next point
    float radiusScale;     // 0x14, the region's radius scale here
    uint32_t nextPoint; // 0x18, the next point's index
};
// Kind 24's per player value, 48 bytes on the Xbox.
struct Objective24Player
{
    Vec4 effectSize;        // 0x00, (half the length of the box max's x and z, its y, the same, 0)
    uint64_t lastScoreTime; // 0x10, online: the clock when the score last rose, or 0 outside the region
    uint32_t score;         // 0x18, the score
    uint8_t isRideInRegion; // 0x1C, set while its vehicle is in the region
    uint8_t isInRegion;     // 0x1D, set while its entity is in the region
    Effect* effect;         // 0x20, the gaining points effect
    float secondsInRegion;  // 0x24, offline: the seconds in the region
};
struct Objective24 : Objective
{
    LevelShape* region;      // 0x80, the region it moves along the path
    float avatarRaise;       // 0x84, a share of the region's height the avatar sits above it
    Entity* avatar;          // 0x88, the region's avatar, or null
    int32_t regionIndicator; // 0x8C, the indicator type
    float avatarWidth;       // 0x90, the avatar's width
    float regionRadius;      // 0x94, the region's radius
    float avatarHeight;      // 0x98, the avatar's height
    InlineArray path;        // 0x9C, Objective24Point each
    uint8_t isPathFreed;     // 0xB0, set once path is freed
    uint8_t isPathLooped;    // 0xB1, set when the path loops
    int32_t tickScores[8];   // 0xB4, online: the score a tick gives, by how many other players are in it
    int32_t tickSeconds;     // 0xD4, online: the seconds per tick
    uint8_t showsEffect;     // 0xD8, set to spawn the effect
    uint32_t targetScore;    // 0xDC, the score that ends it
    Objective24Player players[8]; // 0xE0, per player value
    int32_t hasDigitModels;     // 0x260, set when digitModels holds the digit models
    ModelInstance* digitModels[10]; // 0x264, by digit
    float digitHeight;      // 0x28C, the digits' height
    float digitScale;       // 0x290, their scale
    float digitSpacing;     // 0x294, their spacing
    uint64_t pointLeftTime; // 0x298, the clock when the region left its point
    uint32_t lastPoint;     // 0x2A0, the point it left
};
struct Objective25 : Objective
{
    int32_t needsAtLeast;    // 0x80, set: the score must reach targetScore; clear: stay at or under it
    int32_t targetScore;     // 0x84
    int32_t isPass;          // 0x88, set: meeting it is done; clear: failed
    int32_t waitsWhileUnmet; // 0x8C, while set not meeting it gives nothing
};
struct Objective26 : Objective
{
    Array* objects;           // 0x80, the objects with flag 0x40000 or 0x80000
    int32_t endsOnCount;      // 0x84, set to end it on the player's count
    int32_t endsAboveLimit;   // 0x88, set: it ends once the count passes countLimit; clear: while it's under
    int32_t countLimit;       // 0x8C
    int32_t pointsPerCount;   // 0x90, the points per count
    int32_t isPass;           // 0x94, set: ending is done; clear: failed
    int32_t onlyForcedInWait; // 0x98, set: during the wait a contact only counts when its message's unk08 is set
    float unk9C;              // 0x9C, the last contact message's unk10; while set a counted object becomes target
    float waitAfterCount;     // 0xA0, the wait after a count
    Entity* target;           // 0xA4, the target object, or null
    uint8_t unkA8[4];
    int32_t followsTarget;     // 0xAC, set while the player's ride is sent after target
    float waitsLeft[2];        // 0xB0, per player slot: the wait left
    float targetStopSpeed;     // 0xB8, the target's speed under which that ends
    int32_t counts[2];         // 0xBC, per player slot: the count
    Entity* lockedEntities[8]; // 0xC4, per player value: the entity whose body->noInputCount it raised
};
struct Objective27 : Objective
{
    int32_t stopsTime; // 0x80, what the start puts in the level's clockStopped
};
// A player value's lives in kind 28, 8 bytes on the Xbox.
struct Objective28Lives
{
    int32_t count;        // 0x00, the count
    uint8_t wasDestroyed; // 0x04, set while the player's vehicle is destroyed
};
struct Objective28 : Objective
{
    const LevelShape* region; // 0x80, the region
    Entity* avatar;            // 0x84, what FnTable82100A40_shared spawned in it, or null
    int32_t outsideDamage;     // 0x88
    int32_t damageInterval;    // 0x8C
    int32_t startLives;        // 0x90, the count each player value starts with
    uint8_t addsLives;         // 0x94, set: a destroyed vehicle raises the count by livesStep; clear: lowers it
    int32_t livesStep;         // 0x98
    uint8_t countsLives;       // 0x9C, set to count at all
    uint8_t failsWithoutLives; // 0x9D, set to fail a player whose count reaches 0
    uint8_t wrecksDestroyed;   // 0x9E
    InlineArray objects; // 0xA0, the objects of type 385, a pointer each
    AssetId healthIndicator;    // 0xB4, the health indicator
    AssetId destroyedIndicator; // 0xB8, the destroyed indicator
    Objective28Lives playerLives[8]; // 0xBC, per player value
};
struct Objective29 : Objective
{
    float pointsPerPenalty; // 0x80
    Array* objects;         // 0x84, the objects with flag 0x200000
};
struct Objective30 : Objective
{
    Array* objects;      // 0x80, the objects with flag 0x400000 not yet down
    int32_t targetCount; // 0x84, how many must go down, or 0 for all
    int32_t holdsPlayer; // 0x88, set to hold the player's ride and frame the start while it plays out
    int32_t pointsEach;  // 0x8C, the points each, or 0 for what the object says
    int32_t score;       // 0x90, their points added up, the score
    float waitAfterFall; // 0x94, how long after the last fall it waits
    float waitLeft;      // 0x98, the wait left
    int32_t wasHit;      // 0x9C, set once one has been hit
    int32_t downCount;   // 0xA0, how many are down
    Entity* lockedEntities[8]; // 0xA4, per player value: the entity whose body->noInputCount it raised
};
struct Objective31 : Objective
{
    int32_t unk80; // 0x80, what the start puts in the level entities' isStickReversed; the end puts its negation
};
struct Objective32 : Objective
{
    uint8_t isSettled[8];       // 0x80, per player value: set once seated in its vehicle and settled
    uint8_t wasVehicleReset[8]; // 0x88, per player value: set once its vehicle was reset
    uint32_t settledCount;      // 0x90, how many isSettled are set
    uint8_t tookTransitionHold; // 0x94, set once the start took a transition hold
    uint8_t releasedHold;       // 0x95, set once it was released
    uint8_t unk96[2];
    WorldLevel* gameLevel; // 0x98, the level
};
// An object kind 33 watches, 8 bytes on the Xbox.
struct Objective33Entry
{
    WorldEntityObject* object; // 0x00
    uint8_t wasResetSent;      // 0x04, set once its state bits went out
    uint8_t hasReset;          // 0x05, set once its net object cleared isResetting again
};
struct Objective33 : Objective
{
    WorldLevel* gameLevel; // 0x80, the level
    InlineArray objects;   // 0x84, Objective33Entry each
    uint64_t startTime;    // 0x98, the game clock at the start
};
// An entity kind 34 holds in place, 48 bytes on the Xbox.
struct Objective34Entry
{
    Entity* entity; // 0x00
    Vec4 position;  // 0x10, its position at the start
    Vec4 rotation;  // 0x20, its rotation at the start
};
struct Objective34 : Objective
{
    WorldLevel* gameLevel; // 0x80, the level
    int32_t skipsDialogs; // 0x84, set to skip the scorer dialogs
    uint8_t freezesWorld; // 0x88, set to freeze the world and hold the map's objects in place
    uint64_t startTime;   // 0x90, the game clock at the start
    int64_t holdTime;     // 0x98, the record's time in thousandths
    InlineArray objects; // 0xA0, Objective34Entry each
};
struct Objective35 : Objective
{
    WorldLevel* gameLevel; // 0x80, the level
    int32_t score;          // 0x84, the score it gives
    uint8_t onlyForWinner;  // 0x88, set to give it only to the game object's winner
    int32_t givenScores[8]; // 0x8C, per player value: the score given
};
struct Objective36 : Objective
{
    float gravity;      // 0x80, the world's gravityScale from the start
    float savedGravity; // 0x84, the world's gravityScale at the setup, put back at the end
};
struct Objective37 : Objective
{
    Array* objects;  // 0x80, the objects with flag 0x20
    int32_t unk84;
    int32_t objectIndicator; // 0x88, a name id
    int32_t objectCount;     // 0x8C, how many objects
    int32_t score;           // 0x90, how many were left at the end, the score
};
struct Objective38 : Objective
{
    int32_t region;      // 0x80, a region id
    float stillTime;     // 0x84, how long to stay still in it
    int32_t wantsAvatar; // 0x88
    float timesStill[8]; // 0x8C, per player value: how long they've stayed still in it
    Entity* avatar; // 0xAC, the region's avatar FnTable82100A40_shared made, or null
};
struct Objective39 : Objective
{
    int32_t viewportAsset;    // 0x80, what the start hands the full viewport, if set
    int32_t viewportCount;    // 0x84, the full viewport scene's timePurchaseCount
    int32_t timePerCount;     // 0x88, what each of viewportCount takes off the score
    int32_t wasViewportShown; // 0x8C, set once the full viewport has shown
};
struct Objective40 : Objective
{
    int32_t showsScore;   // 0x80, whether the score elements show
    int32_t shownNumber;  // 0x84, the number they show
    int32_t clearsScores; // 0x88, set to clear the player's group scores
};

template <typename T>
T* At(Group* group, uint32_t index)
{
    return static_cast<T*>(group->objectives[index]);
}
} // namespace

// 0x82549A38. With a mask, the world's objects also need one of its bits in gameRef.
int32_t FnTable82100A40_shared_82549A38(GameWorld* world, uint32_t mask, Array** objects, uint32_t flags)
{
    int32_t count = 0;
    for (auto* it = InlineArray_Begin<WorldObjectEntry>(world->objects);
         it < InlineArray_End<WorldObjectEntry>(world->objects); ++it)
    {
        WorldEntityObject* const object = it->object;
        if ((object->typeBits & flags) && (!mask || (object->gameRef & mask)))
        {
            ++count;
            *static_cast<WorldEntityObject**>(Array_Push(objects)) = object;
        }
    }
    WorldLevel* const level = world->level;
    for (auto** it = InlineArray_Begin<WorldEntityObject*>(level->vehicleBlocks);
         it < InlineArray_End<WorldEntityObject*>(level->vehicleBlocks); ++it)
    {
        if ((*it)->typeBits & flags)
        {
            ++count;
            *static_cast<WorldEntityObject**>(Array_Push(objects)) = *it;
        }
    }
    return count;
}

// 0x825496C0. The first type 22 element with the mask in the group, 0 for none.
uint16_t FnTable82100A40_util_825496C0(const LevelElementLists* lists, uint32_t mask, int32_t group)
{
    uint16_t id = LevelElements_FindIdByType(lists, 22, true, mask, false);
    while (id && static_cast<const LevelElement22*>(LevelElements_FindById(lists, id))->group != group)
        id = LevelElements_FindNextIdByType(lists, id, 22, true, mask);
    return id;
}

// 0x82549730. The point after this one: its linkedElementId, else the first of the group it leads to, 0 for none.
uint16_t FnTable82100A40_util_82549730(const LevelElementLists* lists, uint16_t id, uint32_t mask)
{
    const LevelElement* const element = LevelElements_FindById(lists, id);
    const uint16_t next = element ? element->linkedElementId : 0;
    if (next)
        return next;
    // The Xbox looks the element up again here without checking it.
    const int32_t group = static_cast<const LevelElement22*>(element)->nextGroup;
    return group ? FnTable82100A40_util_825496C0(lists, mask, group) : 0;
}

// 0x823D4C58
void FnTable82100A40_shared_823D4C58(ObjectivePoint* point, int32_t shape, const Vec4* position, const float* angles,
                                     float halfWidth, float halfExtent, float minSpeed, Entity* entity, int32_t keepsState,
                                     int32_t selector, uint16_t elementId)
{
    point->position[0] = position->x;
    point->position[1] = position->y;
    point->position[2] = position->z;
    point->angles[0] = angles[0];
    point->angles[1] = angles[1];
    point->angles[2] = angles[2];
    point->shape = shape;
    point->halfWidth = halfWidth;
    point->entity = entity;
    point->halfExtent = halfExtent;
    point->keepsState = keepsState;
    point->minSpeed = minSpeed;
    point->elementId = elementId;
    const int32_t state = selector == 0 ? 4 : selector == 1 ? 1 : 0;
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
            FnTable82100A40_util_823D4D20(point, state, player);
    }
}

// 0x823D4D20. Shows the point's object in the state to the player: its 4-bit value 0 in the slot's copy, then
// message 230. The Xbox doesn't check the object.
void FnTable82100A40_util_823D4D20(ObjectivePoint* point, int32_t state, Profile* player)
{
    if (point->keepsState)
        return;
    const uint32_t slot = Player_SlotFromController(player);
    point->shownStates[slot] = state;
    Entity* const entity = point->entity;
    const auto value = static_cast<uint8_t>(state);
    if (entity->onModelValue)
        entity->onModelValue(entity, 0, value, false);
    if (auto* const instance = reinterpret_cast<ModelInstance*>(entity->model))
    {
        ModelInstance_8C& values = instance->objectValues;
        uint8_t* const copy = slot ? values.secondSlotValues : values.firstSlotValues;
        copy[0] = static_cast<uint8_t>((copy[0] & 0xF0) | value);
        (slot ? values.secondSlotChanged : values.firstSlotChanged) = 1;
    }
    if (entity->secondModel)
        Common_util_822E8258(&entity->secondModel->objectValues, 0, value);
    WorldMessageGateState message;
    WorldMessage_Init(&message, kObjMsgBanjoAvatarGateChangeState);
    message.playerSlot = slot;
    message.state = state;
    reinterpret_cast<WorldActorObject*>(entity)->vf3(&message);
}

// 0x825015F0. The group with the id, or null.
ObjectiveGroup* WorldHook4_util_825015F0(WorldLevel* level, int32_t id)
{
    for (uint32_t i = 0; i < level->objectiveGroupCount; ++i)
    {
        if (level->objectiveGroups[i].groupId == id)
            return &level->objectiveGroups[i];
    }
    return nullptr;
}

// 0x823D8D18. Takes the objective's indicators away, then runs its kind's end.
void WorldHook4_shared_823D8D18(Objective* objective)
{
    if (objective->indicators)
    {
        HudIndicators_DestroySet(&objective->world->level->indicators, objective->indicators);
        objective->indicators = nullptr;
    }
    kObjectiveKinds[objective->kind].stop(objective);
}

// The setups, one per objective kind: each fills the objective at the index from its record and returns 0 to stop.
namespace
{
// 0x8250D7D0
int32_t FnTable82100A40_0(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    GameWorld* const world = level->world;
    Array* const first = Collect(world, static_cast<uint32_t>(mask), 0x2000, 10);
    Array* const second = Collect(world, static_cast<uint32_t>(mask), 0x4000, 10);
    const auto region = static_cast<uint16_t>(Word(record, 0x14));
    const int32_t marksRegion = Word(record, 0x18);
    const int32_t name = Name(record, 0x60);
    const int32_t name2 = Name(record, 0x20);
    const int32_t scorePerObject = Word(record, 0x1C);
    const int32_t count = Word(record, 0x10);
    auto* const objective = At<Objective0>(group, index);
    objective->indicators = CreateSet(objective);
    objective->region = region;
    const int32_t firstCount = count ? count : static_cast<int32_t>(Array_Count(first));
    objective->objectsLeft = firstCount;
    objective->secondObjectsLeft = count ? count : static_cast<int32_t>(Array_Count(second));
    objective->targetCount = firstCount;
    objective->scorePerObject = scorePerObject;
    objective->objects = first;
    objective->secondObjects = second;
    objective->objectIndicator = name2;
    objective->regionIndicator = name;
    objective->regionTexture = RegionTexture(objective->world, region, marksRegion);
    return 1;
}

void FnTable82100A40_1_helper(Objective1* objective, int32_t count, float margin, int32_t testsPreviousPoint, int32_t score,
                              int32_t indicator, int32_t hidesUntilStart, int32_t hidesAllPoints, float time, int32_t laps, int32_t resetsPoints,
                              int32_t usesSpeedGates);
void FnTable82100A40_util_823E5A58(Objective1* objective);

// 0x8250D3E8. Counts the group's points with a kind, has the helper make them, then fills them in order; with
// neither hidesUntilStart nor hidesAllPoints set, points from the fourth on are hidden.
int32_t FnTable82100A40_1(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    GameWorld* const world = level->world;
    const auto bits = static_cast<uint32_t>(mask);
    const int32_t pointGroup = Word(record, 0x1C);
    Array* const objects = Collect(world, bits, 0x1000000, 8);
    const LevelElementLists* const lists = world->elementLists;
    const auto hasKind = [&](uint16_t id) {
        return static_cast<const LevelElement22*>(LevelElements_FindById(lists, id))->gateShape != 0;
    };
    const uint16_t first = FnTable82100A40_util_825496C0(lists, bits, pointGroup);
    if (first)
    {
        int32_t count = 0;
        uint16_t id = first;
        do
        {
            if (hasKind(id))
                ++count;
            id = FnTable82100A40_util_82549730(lists, id, bits);
        } while (id != first && id);
        if (count)
        {
            FnTable82100A40_1_helper(At<Objective1>(group, index), count, Float(record, 0x10), Word(record, 0x14),
                                     Word(record, 0x18), Name(record, 0x20), Word(record, 0x60), Word(record, 0x64),
                                     Float(record, 0x68), Word(record, 0x6C), Word(record, 0x70),
                                     Word(record, 0x74));
            int32_t filled = 0;
            id = FnTable82100A40_util_825496C0(lists, bits, pointGroup);
            while (id)
            {
                if (hasKind(id))
                {
                    auto* const points = At<Objective1>(group, index)->points;
                    FillPoint(world, &points->data[filled], id, filled);
                    ++filled;
                }
                id = FnTable82100A40_util_82549730(lists, id, bits);
                if (id == first)
                    break;
            }
        }
    }

    const int32_t name = Name(record, 0x78);
    auto* const objective = At<Objective1>(group, index);
    WorldPath* entry = objective->world->paths;
    for (; entry; entry = entry->next)
    {
        const bool inMask = bits ? (entry->groupMask & bits) != 0 : entry->groupMask == 0;
        if (inMask && entry->group == pointGroup)
            break;
    }
    objective->path = entry;
    if (entry)
        entry->lapCount = Word(record, 0x6C);
    objective->objectIndicator = name;
    objective->objects = objects;
    if (objective->points)
    {
        const int32_t from = objective->hidesUntilStart || objective->hidesAllPoints ? 0 : 3;
        for (int32_t i = from; i < objective->points->count; ++i)
        {
            if (Entity* const entity = objective->points->data[i].entity)
                avatar_Hide(entity, 1);
        }
    }
    FnTable82100A40_util_823E5A58(objective);
    return 1;
}

// 0x823D9298. Spawns the blueprint at the origin as the shape to match and keeps the blocks; the region texture
// only when wanted.
void FnTable82100A40_2_helper(Objective2* objective, GameWorld* world, uint16_t region,
                              const AssetId* blueprint, Array* blocks, int32_t points, int32_t indicator,
                              int32_t texture)
{
    static constexpr Vec4 kIdentity = {0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
    const Vec4 origin{0.0f, 0.0f, 0.0f, 0.0f};
    {
        BlueprintAssetSpawner spawn(world, blueprint, &origin, &kIdentity);
        Entity* const vehicle = Common_util_8254CEF0(&spawn);
        if (vehicle)
            vehicle->spawnBlueprintId = spawn.blueprintId;
        objective->targetVehicle = vehicle;
        if (vehicle && !objective->isTargetPrepared)
        {
            Common_util_823A5D68(vehicle, true);
            Common_util_823A5D18(vehicle);
            objective->isTargetPrepared = 1;
        }
    }
    objective->region = region;
    objective->blocks = blocks;
    objective->points = points;
    objective->blockIndicator = indicator;
    objective->indicators = HudIndicators_CreateSet(&world->level->indicators, 0);
    for (int32_t& value : objective->counts)
        value = 0;
    objective->regionTexture = RegionTexture(world, region, texture);
}

// 0x8250DB80. Makes each type 23 element's block into a vehicle, then hands them to the helper.
int32_t FnTable82100A40_2(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    GameWorld* const world = level->world;
    Array* const blocks = SpawnBlocks(world, static_cast<uint32_t>(mask),
                                      [](const LevelElement23* element) { return &element->blockAsset; });
    const int32_t texture = Word(record, 0x14);
    const int32_t name = Name(record, 0x20);
    FnTable82100A40_2_helper(At<Objective2>(group, index), world, static_cast<uint16_t>(Word(record, 0x10)),
                             static_cast<const AssetId*>(At(record, 0x18)), blocks, Word(record, 0x1C), name, texture);
    return 1;
}

// 0x823DE920. Follows each object, then frees the list.
void FnTable82100A40_3_helper(Objective3* objective, Array* objects, float score, uint16_t region, int32_t count,
                              int32_t second, ObjectivePoint* point, int32_t shown, int32_t indicator,
                              int32_t scoreRegion, float time, float fast, float fastAcross, uint8_t needRide,
                              int32_t texture, int32_t holograms, int32_t textures, float wait)
{
    objective->indicators = CreateSet(objective);
    for (Objective3Player& player : objective->players)
    {
        player.score = 0.0f;
        player.hasLeftRegion = 0;
        player.waitTime = 0.0f;
    }
    objective->targetScore = score;
    objective->slowTimeLimit = time;
    objective->fastSpeed = fast;
    objective->fastSpeedAcross = fastAcross;
    objective->scoreWait = wait;
    objective->region = region;
    objective->objects = nullptr;
    objective->scoreRegion = scoreRegion;
    objective->locksInput = count;
    objective->gate = point;
    objective->gateIndicator = indicator;
    objective->keepsGateShown = shown;
    objective->needsRide = needRide;
    objective->marksRegion = texture;
    objective->showsHolograms = holograms;
    objective->texturesScoreRegions = textures;
    objective->regionTexture = nullptr;
    objective->unk164 = second;
    InlineArray_Init(&objective->scoredRegions, kPointerSize, 1, 0);
    InlineArray_Init(&objective->scoreRegionTextures, kPointerSize, 5, 0);
    if (objects)
    {
        for (auto** it = Begin<WorldObject7FC>(objects); it < End<WorldObject7FC>(objects); ++it)
        {
            if (!objective->objects)
                objective->objects = Array_Create(sizeof(Objective3Entry), Array_Count(objects));
            auto* const entry = static_cast<Objective3Entry*>(Array_Push(&objective->objects));
            entry->object = *it;
            entry->slowTime = 0.0f;
            entry->scoreTime = 0.0f;
            entry->hasLastPosition = 0;
            entry->passedGate = objective->gate == nullptr;
            entry->lastPosition = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        }
        Mem_Free(objects);
    }
    for (Objective3Player& player : objective->players)
        player.heldEntity = nullptr;
}

// objMsgId_Banjo_Challenge_CanCheckObjectsDistance, 8 bytes on the Xbox.
struct CanCheckDistanceMessage : WorldMessage
{
    int32_t canCheck; // 0x04, set by the objects that can
};

// 0x8250E450. With a group, a point at its first element; then the objects with flag 0x100000 that answer
// message 255.
int32_t FnTable82100A40_3(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    GameWorld* const world = level->world;
    const LevelElementLists* const lists = world->elementLists;
    const auto bits = static_cast<uint32_t>(mask);
    uint16_t id = 0;
    ObjectivePoint* point = nullptr;
    if (const int32_t pointGroup = Word(record, 0x20))
        id = FnTable82100A40_util_825496C0(lists, bits, pointGroup);
    if (id)
    {
        point = static_cast<ObjectivePoint*>(Mem_Alloc(sizeof(ObjectivePoint)));
        FillPoint(world, point, id, 0);
    }

    const auto region = static_cast<uint16_t>(Word(record, 0x14));
    const int32_t scoreRegion = Word(record, 0x68);
    Array* objects = Array_Create(kPointerSize, 2);
    for (auto* it = InlineArray_Begin<WorldObjectEntry>(world->objects);
         it < InlineArray_End<WorldObjectEntry>(world->objects); ++it)
    {
        WorldEntityObject* const object = it->object;
        if (bits && !(object->gameRef & bits))
            continue;
        if (!(object->typeBits & 0x100000))
            continue;
        CanCheckDistanceMessage message;
        WorldMessage_Init(&message, kObjMsgBanjoChallengeCanCheckObjectsDistance);
        message.canCheck = 0;
        object->vf3(&message);
        if (message.canCheck)
            *static_cast<WorldEntityObject**>(Array_Push(&objects)) = object;
    }
    FnTable82100A40_3_helper(At<Objective3>(group, index), objects, Float(record, 0x10), region, Word(record, 0x18),
                             Word(record, 0x1C), point, Word(record, 0x64), Name(record, 0x24), scoreRegion,
                             Float(record, 0x74), Float(record, 0x78), Float(record, 0x7C),
                             Word(record, 0x80) != 0, Word(record, 0x6C), Word(record, 0x88), Word(record, 0x70),
                             Float(record, 0x84));
    return 1;
}

// Online, the avatar FnTable82100A40_shared made in each kind 4 region, by region id.
std::map<uint32_t, Entity*> g_regionAvatars; // 0x82E1BE60
// Online, the id of the first region with flag 0x10000, or -1; kind 4 times objects out of it.
int32_t g_timedRegion; // 0x82E1BE80

void FnTable82100A40_util_823DA560(Objective4* objective);

// 0x823DA248. Online, spawns the asset in the region once per id when it's of type 0; offline, marks the region
// with a texture when asked. Follows each object, then frees the list.
void FnTable82100A40_4_helper(Objective4* objective, Array* objects, int32_t count, int32_t fail, bool inside,
                              int32_t region, int32_t points, bool slow, float speed, int32_t once, int32_t objectsVanish,
                              bool glow, int32_t colour, int32_t indicator, int32_t regionIndicator, int32_t texture,
                              const char* name, int32_t side, const AssetId* asset, bool tintsAvatar, bool tintsObjects, bool sideOnly,
                              bool creatorOnly, bool usesSideState, bool objectsReturn, float distance, const uint32_t* dialog)
{
    constexpr uint32_t kRegionTimed = 0x10000;
    GameWorld* const world = objective->world;
    objective->indicators = CreateSet(objective);
    for (auto& value : objective->totals)
    {
        value.points = 0;
        value.count = 0;
    }
    objective->countsInside = inside;
    objective->region = region;
    if (const LevelShape* const shape = FindShape(world, region))
    {
        if (g_isOnline)
        {
            const auto key = static_cast<uint32_t>(region);
            if (!g_regionAvatars.count(key) && !shape->type && *asset)
            {
                Entity* const avatar = FnTable82100A40_shared(world, shape, asset, nullptr, nullptr);
                g_regionAvatars[static_cast<uint32_t>(objective->region)] = avatar;
            }
        }
        else if (texture)
            objective->regionTexture = UsesStr_regiontexture_82543450(world, const_cast<LevelShape*>(shape));
    }
    if (g_isOnline)
    {
        g_timedRegion = -1;
        for (const LevelShape* shape = world->levelShapes.begin; shape < world->levelShapes.end; ++shape)
        {
            if (shape->flags & kRegionTimed)
            {
                g_timedRegion = shape->id;
                break;
            }
        }
    }
    for (auto** it = Begin<WorldObject7FC>(objects); it < End<WorldObject7FC>(objects); ++it)
    {
        auto* const entry = static_cast<Objective4Entry*>(InlineArray_Push(&objective->entries));
        entry->object = *it;
        for (int32_t i = 0; i < 8; ++i)
        {
            entry->isCounted[i] = 0;
            entry->countedForGood[i] = 0;
            entry->isScored[i] = 0;
            entry->points[i] = 0;
        }
        entry->outsideSince = 0;
        entry->collector = -1;
    }
    Mem_Free(objects);
    objective->slowSpeed = speed;
    objective->targetCount = count;
    objective->failCount = fail;
    objective->pointlessCount = 0;
    objective->pointsEach = points;
    objective->needsSlow = slow;
    objective->countsOnce = once;
    objective->objectsVanish = objectsVanish;
    objective->glowsWhenCounted = glow;
    objective->glowColour = colour;
    objective->objectIndicator = indicator;
    objective->regionIndicator = regionIndicator;
    objective->marksRegion = texture;
    String_CopyTruncated(objective->countedEffect, sizeof(objective->countedEffect), name);
    objective->dialogDistance = distance;
    objective->wasDialogPlayed = 0;
    objective->dialog = *dialog;
    for (auto& sides : objective->pointsBySide)
        sides[0] = sides[1] = 0;
    objective->side = side;
    objective->tintsAvatar = tintsAvatar;
    objective->tintsObjects = tintsObjects;
    objective->sideOnly = sideOnly;
    objective->creatorOnly = creatorOnly;
    objective->usesSideState = usesSideState;
    objective->objectsReturn = objectsReturn;
    if (g_isOnline)
        FnTable82100A40_util_823DA560(objective);
}

// 0x8250E710
int32_t FnTable82100A40_4(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    Array* const objects = Collect(level->world, static_cast<uint32_t>(mask), 3, 10);
    const int32_t name = Name(record, 0xC0);
    const int32_t name2 = Name(record, 0x40);
    FnTable82100A40_4_helper(At<Objective4>(group, index), objects, Word(record, 0x1C), Word(record, 0x20),
                             Word(record, 0x10) == 1, Word(record, 0x14), Word(record, 0x24),
                             Word(record, 0x28) != 0, Float(record, 0x2C), Word(record, 0x30), Word(record, 0x34),
                             Word(record, 0x38) != 0, Word(record, 0x3C), name2, name, Word(record, 0x18),
                             static_cast<const char*>(At(record, 0x100)), Word(record, 0x128),
                             static_cast<const AssetId*>(At(record, 0x12C)), Word(record, 0x130) != 0,
                             Word(record, 0x134) != 0, Word(record, 0x138) != 0, Word(record, 0x13C) != 0,
                             Word(record, 0x140) != 0, Word(record, 0x144) != 0, Float(record, 0x120),
                             static_cast<const uint32_t*>(At(record, 0x124)));
    return 1;
}

// 0x8250E878
int32_t FnTable82100A40_5(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    auto* const objective = At<Objective5>(group, index);
    objective->targetCount = Word(record, 0x10);
    objective->countedFlag = Word(record, 0x14);
    objective->pointsPerCount = Word(record, 0x18);
    for (int32_t& value : objective->counts)
        value = 0;
    return 1;
}

// 0x8250E938
int32_t FnTable82100A40_6(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    Array* const objects = CollectExact(level->world, static_cast<uint32_t>(mask), 0x30);
    const int32_t showsPoints = Word(record, 0x58);
    const int32_t name = Name(record, 0x18);
    auto* const objective = At<Objective6>(group, index);
    objective->indicators = CreateSet(objective);
    objective->pointsEach = Word(record, 0x10);
    objective->targetCount = Word(record, 0x14);
    objective->goneCount = 0;
    objective->objects = objects;
    objective->objectIndicator = name;
    objective->score = 0;
    objective->showsPoints = showsPoints;
    return 1;
}

// The object's height, by objMsgId_Object_GetPosition.
float Height(WorldObject7FC* object)
{
    WorldMessagePosition position;
    WorldMessage_Init(&position, kObjMsgObjectGetPosition);
    object->vf3(&position);
    return position.position.y;
}

// Keeps each object and its height.
void TakeHeights(InlineArray* entries, const Array* objects)
{
    for (auto** it = Begin<WorldObject7FC>(objects); it < End<WorldObject7FC>(objects); ++it)
    {
        auto* const entry = static_cast<Objective7Entry*>(InlineArray_Push(entries));
        entry->object = *it;
        entry->startHeight = Height(*it);
    }
}

// 0x823E7BE0. The Xbox builds the message once and hands the same one to every object.
void FnTable82100A40_7_helper(Objective7* objective, const Array* first, const Array* second, float height,
                              int32_t indicator)
{
    objective->targetHeight = height;
    objective->highest = 0.0f;
    InlineArray_Init(&objective->firstObjects, sizeof(Objective7Entry), (first->end - first->begin) / first->elementSize, 0);
    InlineArray_Init(&objective->secondObjects, sizeof(Objective7Entry), (second->end - second->begin) / second->elementSize,
                     0);
    objective->indicators = CreateSet(objective);
    objective->objectIndicator = indicator;
    TakeHeights(&objective->firstObjects, first);
    TakeHeights(&objective->secondObjects, second);
}

// 0x8250D718. The helper gets the objects with flags 0x100 and 0x200, which are freed after.
int32_t FnTable82100A40_7(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    Array* const first = Collect(level->world, static_cast<uint32_t>(mask), 0x100, 2);
    Array* const second = Collect(level->world, static_cast<uint32_t>(mask), 0x200, 2);
    FnTable82100A40_7_helper(At<Objective7>(group, index), first, second, Float(record, 0x10), Name(record, 0x14));
    Mem_Free(first);
    Mem_Free(second);
    return 1;
}

// 0x8250EAC8. Like setup 2, but only for the elements whose block is the record's; the record's asset is made.
int32_t FnTable82100A40_8(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    const auto* const asset = static_cast<const AssetId*>(At(record, 0x10));
    Array* const blocks =
        SpawnBlocks(level->world, static_cast<uint32_t>(mask), [asset](const LevelElement23* element) {
            return Movie_SameAsset(&element->blockAsset, asset) ? asset : nullptr;
        });
    const int32_t name = Name(record, 0x20);
    auto* const objective = At<Objective8>(group, index);
    objective->indicators = CreateSet(objective);
    objective->vehicleAsset = Word(record, 0x14);
    objective->blocks = blocks;
    // The Xbox counts the blocks without checking that there were elements to make them.
    objective->pointsEach = Word(record, 0x1C);
    objective->blockIndicator = name;
    objective->blockCount = blocks ? static_cast<int32_t>(Array_Count(blocks)) : 0;
    return 1;
}

// 0x8250F1C0
int32_t FnTable82100A40_9(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    Array* const objects = Collect(level->world, static_cast<uint32_t>(mask), 12, 5);
    const int32_t name = Name(record, 0x1C);
    auto* const objective = At<Objective9>(group, index);
    objective->indicators = CreateSet(objective);
    objective->targetCount = Word(record, 0x10);
    objective->countsStateZero = Word(record, 0x14);
    objective->pointsEach = Word(record, 0x18);
    objective->objects = objects;
    objective->objectIndicator = name;
    objective->passesWhenDone = Word(record, 0x5C);
    objective->keepsObjects = Word(record, 0x60);
    objective->score = 0;
    return 1;
}

// 0x8250F280
int32_t FnTable82100A40_10(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    auto* const objective = At<Objective10>(group, index);
    objective->blockAsset = Word(record, 0x10);
    objective->blockCount = 0;
    objective->targetCount = Word(record, 0x14);
    objective->pointsPerBlock = Word(record, 0x18);
    return 1;
}

// 0x8250E240. Sorts the objects with flag 0x400 or 0x800 into two lists.
int32_t FnTable82100A40_11(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    GameWorld* const world = level->world;
    const auto bits = static_cast<uint32_t>(mask);
    Array* first = Array_Create(sizeof(Objective11Entry), 5);
    Array* second = Array_Create(sizeof(Objective11Entry), 5);
    for (auto* it = InlineArray_Begin<WorldObjectEntry>(world->objects);
         it < InlineArray_End<WorldObjectEntry>(world->objects); ++it)
    {
        WorldEntityObject* const object = it->object;
        if (bits && !(object->gameRef & bits))
            continue;
        Array** list = nullptr;
        if (object->typeBits & 0x400)
            list = &first;
        else if (object->typeBits & 0x800)
            list = &second;
        if (!list)
            continue;
        auto* const entry = static_cast<Objective11Entry*>(Array_Push(list));
        entry->isMarked = 0;
        entry->object = object;
    }
    const int32_t name = Name(record, 0x18);
    const float downHealth = Float(record, 0x10);
    auto* const objective = At<Objective11>(group, index);
    objective->indicators = CreateSet(objective);
    objective->downHealth = downHealth;
    objective->passesWhenDone = Word(record, 0x14);
    objective->objectIndicator = name;
    objective->objects = first;
    objective->secondObjects = second;
    objective->healthLeft = static_cast<int32_t>((1.0f - downHealth) * 1000.0f);
    objective->badgeTexture = Word(record, 0x58);
    objective->unk98 = Word(record, 0x5C);
    return 1;
}

// 0x8250E388
int32_t FnTable82100A40_12(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    const float speedLimit = Float(record, 0x1C);
    auto* const objective = At<Objective12>(group, index);
    objective->speedLimit = speedLimit;
    objective->needsFast = Word(record, 0x18);
    objective->passesWhenDone = Word(record, 0x10);
    objective->endsAtOnce = Word(record, 0x14);
    for (auto& entry : objective->players)
    {
        entry.metFirstHalf = 0;
        entry.followsRide = 0;
    }
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
            continue;
        if (MapScene* const scene = Common_util_822289D8(g_app->layoutStack, player))
            FnTable82100A40_util(scene, speedLimit);
    }
    return 1;
}

// 0x8250E670
int32_t FnTable82100A40_13(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    auto* const objective = At<Objective13>(group, index);
    objective->exemptsPlayers = Word(record, 0x10);
    objective->exemptsOthers = Word(record, 0x14);
    for (int32_t& value : objective->wasInRide)
        value = 0;
    return 1;
}

// 0x8250E6B0
int32_t FnTable82100A40_14(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record*)
{
    At<Objective14>(group, index)->objects = Collect(level->world, static_cast<uint32_t>(mask), 64, 2);
    return 1;
}

// 0x8250E8C0
int32_t FnTable82100A40_15(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    auto* const objective = At<Objective15>(group, index);
    objective->delay = Float(record, 0x10);
    objective->dialog = Word(record, 0x14);
    objective->dialogId = -1;
    objective->endResult = Word(record, 0x18);
    objective->isOver = 0;
    objective->result = 0;
    return 1;
}

// 0x8250E900
int32_t FnTable82100A40_16(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    auto* const objective = At<Objective16>(group, index);
    objective->elementGroups = Word(record, 0x10);
    objective->addsGroups = Word(record, 0x14);
    objective->isPass = Word(record, 0x18);
    objective->undoesAtEnd = Word(record, 0x1C);
    return 1;
}

// 0x8250EA28
int32_t FnTable82100A40_17(WorldLevel*, Group* group, uint32_t index, int32_t, const Record*)
{
    for (int32_t& value : At<Objective17>(group, index)->wasOutOfRide)
        value = 0;
    return 1;
}

// 0x8250EA58
int32_t FnTable82100A40_18(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    const int32_t type = ObjType_FindByName(static_cast<const char*>(At(record, 0x20)));
    auto* const objective = At<Objective18>(group, index);
    objective->unk88 = Float(record, 0x18);
    objective->unk94 = Word(record, 0x60);
    objective->unk8C = Float(record, 0x1C);
    objective->isPass = Word(record, 0x64);
    objective->unk80 = Word(record, 0x10);
    objective->unk84 = Word(record, 0x14);
    objective->objectType = type;
    return 1;
}

// 0x8250F2B8
int32_t FnTable82100A40_19(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    auto* const objective = At<Objective19>(group, index);
    objective->targetDistance = Float(record, 0x14);
    objective->passesWhenDone = Word(record, 0x18);
    objective->targetTime = Float(record, 0x10);
    for (float& value : objective->timesAndDistances)
        value = 0.0f;
    return 1;
}

// 0x8250F308. A type 16 script condition on the record's object type.
int32_t FnTable82100A40_20(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    const int32_t name = Name(record, 0x50);
    const int32_t type = ObjType_FindByName(static_cast<const char*>(At(record, 0x10)));
    auto* const objective = At<Objective20>(group, index);
    memset__wrapper_823A0BE0(&objective->condition, kScriptConditionKind20, nullptr);
    objective->condition.firstArg.i = type;
    objective->objectIndicator = name;
    objective->condition.fourthArg.i = 0;
    objective->condition.thirdArg.f = 0.0f;
    objective->indicators = CreateSet(objective);
    objective->condition.isRemovedOnceMet = 1;
    return 1;
}

// 0x8250F3A0. The only setup that stops the group.
int32_t FnTable82100A40_21(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    auto* const objective = At<Objective21>(group, index);
    objective->elementGroups = Word(record, 0x10);
    objective->resetsGroups = Word(record, 0x14);
    objective->holdsTransition = 0;
    objective->wasGameSetUp = 0;
    objective->holdsWorldGroups = 0;
    objective->isCountdownDone = 0;
    objective->wasDialogQueued = 0;
    objective->wasCountdownShown = 0;
    objective->dialogId = -1;
    objective->dialog = Word(record, 0x18);
    return 0;
}

// 0x8250F3F0
int32_t FnTable82100A40_22(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    const int32_t region = Word(record, 0x14);
    const float targetTotal = Float(record, 0x10);
    const int32_t wanted = Word(record, 0x18);
    const int32_t name = Name(record, 0x1C);
    auto* const objective = At<Objective22>(group, index);
    objective->indicators = CreateSet(objective);
    objective->targetTotal = targetTotal;
    objective->region = region;
    objective->regionIndicator = name;
    objective->regionTexture = RegionTexture(objective->world, region, wanted);
    return 1;
}

constexpr int32_t kObjectType36 = 36;

// 0x823E7618. Keeps each vehicle but those of type 36, and frees the list.
void FnTable82100A40_23_helper(Objective23* objective, Array* objects, uint16_t region, int32_t texture)
{
    objective->region = region;
    const uint32_t count = Array_Count(objects);
    InlineArray_Init(&objective->vehicles, sizeof(Objective23Entry), count, 0);
    for (uint32_t i = 0; i < count; ++i)
    {
        Entity* const vehicle = *static_cast<Entity**>(Array_At(objects, i));
        if (vehicle->type == kObjectType36)
            continue;
        auto* const entry = static_cast<Objective23Entry*>(InlineArray_Push(&objective->vehicles));
        entry->isInRegion = 1;
        entry->vehicle = vehicle;
    }
    Mem_Free(objects);
    objective->regionTexture = RegionTexture(objective->world, region, texture);
}

// 0x8250D968
int32_t FnTable82100A40_23(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    Array* const objects = Collect(level->world, static_cast<uint32_t>(mask), 0x2000, 10);
    FnTable82100A40_23_helper(At<Objective23>(group, index), objects, static_cast<uint16_t>(Word(record, 0x10)),
                              Word(record, 0x14));
    return 1;
}

// An element of kind 24's path.
struct Objective24Element : LevelElement
{
    int32_t secondsToNext; // 0x34, the seconds to the next
};

// Places the entity at the point, through its parent frame when it has one.
void PlaceEntity(Entity* entity, const Vec4& point)
{
    if (Common_util_82217A50(entity))
    {
        const Matrix44& m = entity->attachment->inverseParentFrame;
        entity->translation = Vec4{m.r[0].x * point.x + m.r[1].x * point.y + m.r[2].x * point.z + m.r[3].x,
                             m.r[0].y * point.x + m.r[1].y * point.y + m.r[2].y * point.z + m.r[3].y,
                             m.r[0].z * point.x + m.r[1].z * point.y + m.r[2].z * point.z + m.r[3].z,
                             m.r[0].w * point.x + m.r[1].w * point.y + m.r[2].w * point.z + m.r[3].w};
    }
    else
    {
        entity->translation = point;
    }
    entity->hasTransform = 0;
    entity->wantedPosition = entity->translation;
}

// 0x823E2968. Online: moves the region and its avatar between the points by the clock, flashing the avatar when the
// next leg is short; with advance set, moves on to the next point once the leg's time is up.
void FnTable82100A40_util_823E2968(Objective24* objective, bool advance)
{
    InlineArray& path = objective->path;
    if (path.end == path.data)
        return;
    const uint32_t count = path.count;
    const auto* const points = InlineArray_Begin<Objective24Point>(path);
    const Objective24Point* const from = &points[objective->lastPoint];
    const bool moving = objective->lastPoint < count - 1 || objective->isPathLooped;
    const Objective24Point* const to = moving ? &points[from->nextPoint] : from;
    const uint64_t now = WorldHook4_util_823D5610(Common_util_823D5520());
    const uint64_t duration = static_cast<uint32_t>(1000 * from->secondsToNext);
    const uint64_t elapsed = now - objective->pointLeftTime;
    const float t = duration > 0 ? static_cast<float>(elapsed) / static_cast<float>(duration) : 1.0f;
    LevelShape* const region = objective->region;
    Vec4 at{(to->position.x - from->position.x) * t + from->position.x, (to->position.y - from->position.y) * t + from->position.y,
            (to->position.z - from->position.z) * t + from->position.z, (to->position.w - from->position.w) * t + from->position.w};
    region->center = at;
    const float radius = ((to->radiusScale - from->radiusScale) * t + from->radiusScale) * objective->regionRadius;
    region->extents[2] = radius;
    const float height = region->extents[0];
    Entity* const avatar = objective->avatar;
    if (avatar)
    {
        if (objective->avatarRaise > 0.0f)
            at.y += objective->avatarRaise; // kVecUnitY scaled
        PlaceEntity(avatar, at);
        const Vec4 scale{radius / objective->avatarWidth, height > 0.0f ? height / objective->avatarHeight : 1.0f,
                         radius / objective->avatarWidth, kVecOne.w};
        Common_util_821B8AD0(avatar, &scale, 1);
        Common_util_82217AC8(avatar);
        bool flash = false;
        if (count >= 2 && objective->lastPoint < count - 2)
        {
            const Vec4& after = points[to->nextPoint].position;
            const float dx = to->position.x - after.x;
            const float dy = to->position.y - after.y;
            const float dz = to->position.z - after.z;
            if (std::sqrt(dx * dx + dy * dy + dz * dz) >= 50.0f &&
                static_cast<uint32_t>(1000 * to->secondsToNext) < 2000)
            {
                const uint64_t left = duration > elapsed ? duration - elapsed : 0;
                flash = left <= 5000;
            }
        }
        Common_util_8229D7C8(avatar, flash, 0xFFFFFFFF, 0.25f, 1.0f, 1.0f, 0, 1);
    }
    if (elapsed < duration || !advance || !moving)
        return;
    objective->pointLeftTime = now;
    objective->lastPoint = from->nextPoint;
    entityStateDriveVehicle_util_8252FDE0(objective->avatar, true);
    entityStateDriveVehicle_util_8252FDE0(objective->avatar, false);
}

// 0x823E2580. The path follows the elements' linkedElementId from the given one until it ends or comes back round. The
// Xbox doesn't check that the region, its avatar or (online) a local player's vehicle exist.
void FnTable82100A40_24_helper(Objective24* objective, int32_t region, const AssetId* asset, uint32_t height,
                               uint16_t element, bool loop, const int32_t* points, int32_t seconds, bool effect,
                               uint32_t target, int32_t type, int32_t digits, const AssetId* models, float digitHeight,
                               float digitScale, float digitSpacing)
{
    GameWorld* const world = objective->world;
    LevelShape* shape = nullptr;
    for (LevelShape* it = world->levelShapes.begin; it < world->levelShapes.end; ++it)
    {
        if (it->id == region)
        {
            shape = it;
            break;
        }
    }
    objective->region = shape;
    objective->avatarRaise = static_cast<float>(height) * 0.01f * shape->extents[0];
    objective->regionRadius = shape->extents[2];
    objective->avatar = nullptr;
    if (*asset && !shape->type)
    {
        objective->avatar = FnTable82100A40_shared(world, shape, asset, &objective->avatarWidth, &objective->avatarHeight);
        if (objective->avatar)
        {
            ++objective->avatar->hiddenCount;
            Common_util_82529A80(objective->avatar);
        }
    }
    else
    {
        objective->avatarWidth = 0.0f;
    }
    objective->regionIndicator = type;
    objective->indicators = CreateSet(objective);
    InlineArray_Init(&objective->path, sizeof(Objective24Point), 10, 0); // 32 bytes on the Xbox
    if (element)
    {
        const LevelElementLists* const lists = world->elementLists;
        uint32_t key = element;
        auto* node = static_cast<const Objective24Element*>(LevelElements_FindById(lists, element));
        std::map<uint32_t, uint32_t> seen;
        while (node)
        {
            const uint32_t index = objective->path.count;
            seen[key] = index;
            auto* const point = static_cast<Objective24Point*>(InlineArray_Push(&objective->path));
            point->position = Vec4{node->position[0], node->position[1], node->position[2], 0.0f};
            point->secondsToNext = node->secondsToNext;
            point->radiusScale = node->anglesAndScale[3];
            point->nextPoint = index + 1;
            const uint16_t next = node->linkedElementId;
            if (!next)
            {
                point->nextPoint = index;
                break;
            }
            const auto found = seen.find(next);
            if (found == seen.end())
            {
                key = next;
                node = static_cast<const Objective24Element*>(LevelElements_FindById(lists, next));
            }
            else
            {
                point->nextPoint = found->second;
                node = nullptr;
            }
        }
    }
    objective->isPathLooped = loop;
    objective->tickSeconds = seconds;
    objective->isPathFreed = 0;
    objective->showsEffect = effect;
    objective->targetScore = target;
    for (uint32_t i = 0; i < 8; ++i)
    {
        Objective24Player& player = objective->players[i];
        objective->tickScores[i] = points[i];
        player.secondsInRegion = 0.0f;
        player.lastScoreTime = 0;
        player.score = 0;
        player.isRideInRegion = 0;
        player.isInRegion = 0;
        player.effect = nullptr;
        if (!g_isOnline)
            continue;
        MultiplayerObject* const net = NetPlayer_FindBySlot(static_cast<int32_t>(i));
        if (!net || !NetObj_IsLocal(net) || !net->profile)
            continue;
        const Entity* const vehicle = objective->level->players[Session_LookupPlayerValue(net->profile)].vehicle;
        if (!vehicle)
            continue;
        Vec4 min;
        Vec4 max;
        Common_util_822052E8(vehicle, &min, &max);
        const float width = std::sqrt(max.z * max.z + max.x * max.x) * 0.5f;
        player.effectSize = Vec4{width, max.y, width, 0.0f};
    }
    objective->pointLeftTime = WorldHook4_util_823D5610(Common_util_823D5520());
    objective->lastPoint = 0;
    if (digits)
    {
        objective->digitHeight = digitHeight;
        objective->digitScale = digitScale;
        objective->hasDigitModels = 1;
        objective->digitSpacing = digitSpacing;
        for (uint32_t i = 0; i < 10; ++i)
            objective->digitModels[i] = ModelInstance_Create(&models[i], 0, nullptr, 0);
    }
    FnTable82100A40_util_823E2968(objective, false);
}

// 0x8250D9D8. The helper gets a copy of the record's ten words from 0x94.
int32_t FnTable82100A40_24(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    AssetId models[10];
    for (uint32_t i = 0; i < 10; ++i)
        models[i] = static_cast<AssetId>(Word(record, 0x94 + i * 4));
    const int32_t digits = Word(record, 0x90);
    const int32_t name = Name(record, 0x50);
    FnTable82100A40_24_helper(At<Objective24>(group, index), Word(record, 0x10),
                              static_cast<const AssetId*>(At(record, 0x14)), static_cast<uint32_t>(Word(record, 0x18)),
                              static_cast<uint16_t>(Word(record, 0x1C)), Word(record, 0x20) != 0,
                              static_cast<const int32_t*>(At(record, 0x24)), Word(record, 0x44),
                              Word(record, 0x48) != 0, static_cast<uint32_t>(Word(record, 0x4C)), name, digits, models,
                              Float(record, 0xBC), Float(record, 0xC0), Float(record, 0xC4));
    return 1;
}

// 0x8250F4C8
int32_t FnTable82100A40_25(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    auto* const objective = At<Objective25>(group, index);
    objective->needsAtLeast = Word(record, 0x10) == 1;
    objective->targetScore = Word(record, 0x14);
    objective->isPass = Word(record, 0x18);
    objective->waitsWhileUnmet = Word(record, 0x1C);
    return 1;
}

// 0x8250F508
int32_t FnTable82100A40_26(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    Array* const objects = Collect(level->world, static_cast<uint32_t>(mask), 0xC0000, 5);
    const int32_t kind = Word(record, 0x10);
    auto* const objective = At<Objective26>(group, index);
    objective->endsAboveLimit = kind == 1;
    objective->endsOnCount = kind == 2 ? 0 : 1;
    objective->objects = objects;
    objective->countLimit = Word(record, 0x14);
    objective->pointsPerCount = Word(record, 0x1C);
    objective->isPass = Word(record, 0x18);
    for (uint32_t i = 0; i < 2; ++i)
    {
        objective->waitsLeft[i] = 0.0f;
        objective->counts[i] = 0;
    }
    objective->waitAfterCount = Float(record, 0x24);
    objective->onlyForcedInWait = Word(record, 0x20);
    objective->targetStopSpeed = Float(record, 0x28);
    objective->target = nullptr;
    return 1;
}

// 0x8250F5E8
int32_t FnTable82100A40_27(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    At<Objective27>(group, index)->stopsTime = Word(record, 0x10) == 0;
    return 1;
}

constexpr int32_t kBrawlObjectType = 385;

// 0x823DD878. Spawns the asset in a cylinder region, keeps the objects of type 385 and frees the list.
// The Xbox reads the region's type even when none has the id.
void FnTable82100A40_28_helper(Objective28* objective, uint16_t region, const AssetId* asset, int32_t outsideDamage,
                               int32_t damageInterval, int32_t lives, bool raise, int32_t step, bool count, bool fail,
                               bool wrecksDestroyed, Array* objects, const AssetId* indicator, const AssetId* indicator2)
{
    GameWorld* const world = objective->world;
    objective->region = FindShape(world, region);
    if (!*asset || !objective->region || objective->region->type)
        objective->avatar = nullptr;
    else
        objective->avatar = FnTable82100A40_shared(world, objective->region, asset, nullptr, nullptr);
    objective->outsideDamage = outsideDamage;
    objective->damageInterval = damageInterval;
    objective->addsLives = raise;
    objective->livesStep = step;
    objective->countsLives = count;
    objective->startLives = lives;
    objective->failsWithoutLives = fail;
    objective->wrecksDestroyed = wrecksDestroyed;
    for (Objective28Lives& entry : objective->playerLives)
    {
        entry.count = objective->startLives;
        entry.wasDestroyed = 0;
    }
    objective->healthIndicator = *indicator;
    objective->destroyedIndicator = *indicator2;
    for (auto** it = Begin<Entity>(objects); it < End<Entity>(objects); ++it)
    {
        if ((*it)->tag == kBrawlObjectType)
            *static_cast<Entity**>(InlineArray_Push(&objective->objects)) = *it;
    }
    Mem_Free(objects);
}

// 0x8250DA90. The helper gets the objects with flag 0x10 and the destruction derby indicators.
int32_t FnTable82100A40_28(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    Array* const objects = Collect(level->world, static_cast<uint32_t>(mask), 0x10, 10);
    AssetId health = 0;
    AssetId destroyed = 0;
    NamedAssets_Find("destructionDerbyHealthIndicator", &health);
    NamedAssets_Find("destructionDerbyVehicleDestroyedIndicator", &destroyed);
    FnTable82100A40_28_helper(At<Objective28>(group, index), static_cast<uint16_t>(Word(record, 0x10)),
                              static_cast<const AssetId*>(At(record, 0x14)), Word(record, 0x18), Word(record, 0x1C),
                              Word(record, 0x20), Word(record, 0x24) == 1, Word(record, 0x28),
                              Word(record, 0x2C) != 0, Word(record, 0x30) != 0, Word(record, 0x34) != 0, objects,
                              &health, &destroyed);
    return 1;
}

// 0x8250F610
int32_t FnTable82100A40_29(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    Array* const objects = Collect(level->world, static_cast<uint32_t>(mask), 0x200000, 10);
    auto* const objective = At<Objective29>(group, index);
    objective->pointsPerPenalty = Float(record, 0x10);
    objective->objects = objects;
    return 1;
}

// 0x8250F6A0
int32_t FnTable82100A40_30(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    Array* const objects = Collect(level->world, static_cast<uint32_t>(mask), 0x400000, 10);
    const float waitAfterFall = Float(record, 0x18);
    auto* const objective = At<Objective30>(group, index);
    objective->waitAfterFall = waitAfterFall;
    objective->objects = objects;
    objective->waitLeft = waitAfterFall;
    objective->targetCount = Word(record, 0x10);
    objective->holdsPlayer = Word(record, 0x1C);
    objective->pointsEach = Word(record, 0x14);
    objective->wasHit = 0;
    objective->downCount = 0;
    for (Entity*& raised : objective->lockedEntities)
        raised = nullptr;
    return 1;
}

// 0x8250F680
int32_t FnTable82100A40_31(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    At<Objective31>(group, index)->unk80 = Word(record, 0x10);
    return 1;
}

// 0x8250F750
int32_t FnTable82100A40_32(WorldLevel* level, Group* group, uint32_t index, int32_t, const Record*)
{
    auto* const objective = At<Objective32>(group, index);
    for (uint32_t i = 0; i < 8; ++i)
    {
        objective->isSettled[i] = 0;
        objective->wasVehicleReset[i] = 0;
    }
    objective->gameLevel = level;
    objective->settledCount = 0;
    objective->tookTransitionHold = 0;
    objective->releasedHold = 0;
    return 1;
}

// 0x8250F790. Keeps an entry for each object with the record's flags.
int32_t FnTable82100A40_33(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    Array* const objects =
        Collect(level->world, static_cast<uint32_t>(mask), static_cast<uint32_t>(Word(record, 0x10)), 1);
    auto* const objective = At<Objective33>(group, index);
    objective->gameLevel = level;
    const uint32_t count = Array_Count(objects);
    InlineArray_Init(&objective->objects, sizeof(Objective33Entry), count, 0);
    for (uint32_t i = 0; i < count; ++i)
    {
        auto* const entry = static_cast<Objective33Entry*>(InlineArray_Push(&objective->objects));
        entry->wasResetSent = 0;
        entry->hasReset = 0;
        entry->object = *static_cast<WorldEntityObject**>(Array_At(objects, i));
    }
    Mem_Free(objects);
    objective->startTime = 0;
    return 1;
}

// 0x8250F870
int32_t FnTable82100A40_34(WorldLevel* level, Group* group, uint32_t index, int32_t, const Record* record)
{
    auto* const objective = At<Objective34>(group, index);
    objective->gameLevel = level;
    objective->skipsDialogs = Word(record, 0x10);
    objective->freezesWorld = Word(record, 0x18) != 0;
    objective->startTime = 0;
    objective->holdTime = static_cast<int64_t>(Float(record, 0x14) * 1000.0f);
    return 1;
}

// 0x8250F8C8
int32_t FnTable82100A40_35(WorldLevel* level, Group* group, uint32_t index, int32_t, const Record* record)
{
    auto* const objective = At<Objective35>(group, index);
    objective->gameLevel = level;
    objective->score = Word(record, 0x10);
    objective->onlyForWinner = Word(record, 0x14) == 1;
    for (int32_t& value : objective->givenScores)
        value = 0;
    return 1;
}

// 0x8250F918
int32_t FnTable82100A40_36(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    auto* const objective = At<Objective36>(group, index);
    objective->gravity = Float(record, 0x10);
    objective->savedGravity = objective->world->gravityScale;
    return 1;
}

// 0x8250F940
int32_t FnTable82100A40_37(WorldLevel* level, Group* group, uint32_t index, int32_t mask, const Record* record)
{
    Array* const objects = CollectExact(level->world, static_cast<uint32_t>(mask), 0x20);
    const int32_t name = Name(record, 0x14);
    auto* const objective = At<Objective37>(group, index);
    objective->indicators = CreateSet(objective);
    objective->objects = objects;
    objective->unk84 = Word(record, 0x10);
    objective->score = 0;
    objective->objectIndicator = name;
    objective->objectCount = static_cast<int32_t>(Array_Count(objects));
    return 1;
}

// 0x8250FA40. With wantsAvatar, a cylinder region gets the "regionavatar" asset. The Xbox doesn't check the region.
int32_t FnTable82100A40_38(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    const int32_t region = Word(record, 0x10);
    const int32_t wanted = Word(record, 0x18);
    auto* const objective = At<Objective38>(group, index);
    GameWorld* const world = objective->world;
    objective->stillTime = static_cast<float>(Word(record, 0x14));
    objective->wantsAvatar = wanted;
    objective->region = region;
    LevelShape* found = nullptr;
    for (LevelShape* shape = world->levelShapes.begin; shape < world->levelShapes.end; ++shape)
    {
        if (shape->id == static_cast<uint16_t>(region))
        {
            found = shape;
            break;
        }
    }
    if (wanted)
    {
        AssetId avatar = 0;
        NamedAssets_Find("regionavatar", &avatar);
        if (found->type == kLevelShapeCylinder && avatar)
            objective->avatar = FnTable82100A40_shared(world, found, &avatar, nullptr, nullptr);
    }
    return 1;
}

// 0x8250FB30
int32_t FnTable82100A40_39(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    auto* const objective = At<Objective39>(group, index);
    objective->viewportAsset = Word(record, 0x10);
    objective->timePerCount = Word(record, 0x14);
    objective->viewportCount = 0;
    objective->wasViewportShown = 0;
    return 1;
}

// 0x8250FB60
int32_t FnTable82100A40_40(WorldLevel*, Group* group, uint32_t index, int32_t, const Record* record)
{
    auto* const objective = At<Objective40>(group, index);
    objective->clearsScores = Word(record, 0x18);
    objective->shownNumber = Word(record, 0x14);
    objective->showsScore = Word(record, 0x10);
    return 1;
}

using Setup = int32_t (*)(WorldLevel* level, Group* group, uint32_t index, int32_t mask,
                          const Record* record);

const Setup kObjectiveSetups[41] = { // 0x82100A40
    FnTable82100A40_0,  FnTable82100A40_1,  FnTable82100A40_2,  FnTable82100A40_3,  FnTable82100A40_4,
    FnTable82100A40_5,  FnTable82100A40_6,  FnTable82100A40_7,  FnTable82100A40_8,  FnTable82100A40_9,
    FnTable82100A40_10, FnTable82100A40_11, FnTable82100A40_12, FnTable82100A40_13, FnTable82100A40_14,
    FnTable82100A40_15, FnTable82100A40_16, FnTable82100A40_17, FnTable82100A40_18, FnTable82100A40_19,
    FnTable82100A40_20, FnTable82100A40_21, FnTable82100A40_22, FnTable82100A40_23, FnTable82100A40_24,
    FnTable82100A40_25, FnTable82100A40_26, FnTable82100A40_27, FnTable82100A40_28, FnTable82100A40_29,
    FnTable82100A40_30, FnTable82100A40_31, FnTable82100A40_32, FnTable82100A40_33, FnTable82100A40_34,
    FnTable82100A40_35, FnTable82100A40_36, FnTable82100A40_37, FnTable82100A40_38, FnTable82100A40_39,
    FnTable82100A40_40,
};
} // namespace

// 0x824FC908. State 9: sets up the group's objectives not set up yet, each from the next record of the group, then
// on success the groups its 0x1DD0 entry leads to. The Xbox checks neither the group nor that entry.
int32_t WorldHook4_util_824FC908(WorldLevel* level, int32_t id)
{
    const int32_t mask = level->gameRef;
    Group* const group = WorldHook4_util_825015F0(level, id);
    const ObjectiveGroupLink* links = nullptr;
    for (uint32_t i = 0; i < level->groupLinkCount; ++i)
    {
        if (level->groupLinks[i].groupId == id)
        {
            links = &level->groupLinks[i];
            break;
        }
    }

    int32_t result = 1;
    const Record* record = level->gameRecords;
    for (uint32_t i = 0; result && i < group->objectiveCount; ++i)
    {
        record = NextObjectiveRecord(record, group->groupId);
        Objective* const objective = group->objectives[i];
        if (objective->isSetUp)
            continue;
        objective->level = level;
        objective->isSetUp = 1;
        result = kObjectiveSetups[objective->kind](level, group, i, mask, record);
    }
    if (!result)
        return 0;
    if (links->nextGroupOnPass != -1)
        WorldHook4_util_824FC908(level, links->nextGroupOnPass);
    if (links->nextGroupOnFail != -1 && links->nextGroupOnFail != links->nextGroupOnPass)
        WorldHook4_util_824FC908(level, links->nextGroupOnFail);
    return result;
}

// 0x823AC738
Entity* FnTable82100A40_shared(GameWorld* world, const LevelShape* region, const AssetId* asset,
                               float* radius, float* height)
{
    static constexpr float kNoAngles[3] = {0.0f, 0.0f, 0.0f}; // flt_82105ED0
    const Vec4 position = region->center;
    auto* const entity = reinterpret_cast<Entity*>(
        Common_util_82384028(world, asset, &position, kNoAngles, 1.0f, 0, 0, 0));
    if (!entity)
        return nullptr;
    const float width = entity->capsuleRadius * entity->scaleZ * entity->modelScale;
    const float tall = entity->capsuleHeight * entity->scaleZ * entity->modelScale;
    const float regionHeight = region->extents[0];
    Vec4 scale{0.0f, 0.0f, 0.0f, 0.0f};
    scale.x = region->extents[2] / width;
    scale.z = scale.x;
    scale.y = regionHeight > 0.0f ? regionHeight / tall : 1.0f;
    Common_util_821B8AD0(entity, &scale, 0);
    if (radius)
        *radius = width;
    if (height)
        *height = tall;
    return entity;
}

// The objective kinds' functions, by the 40-byte kObjectiveKinds entries' slots.
namespace
{
// Kind 0: the objects with flag 0x2000 or 0x4000 for the player's side must leave the region.
// 0x823DF2B8. Drops the side's objects no longer in the region; 1 once none are left, and the region's marker goes.
int32_t DataRef_821031BC(Objective* base, int32_t, GameWorld*, Entity* entity, Profile*, float)
{
    auto* const objective = static_cast<Objective0*>(base);
    GameWorld* const world = objective->world;
    Array* const objects = Common_util_82206CB0(entity) ? objective->objects : objective->secondObjects;
    if (objects)
    {
        auto** end = End<WorldObject7FC>(objects);
        for (auto** it = Begin<WorldObject7FC>(objects); it < end; ++it)
        {
            WorldObject7FC* const object = *it;
            WorldMessageInRegion query;
            WorldMessage_Init(&query, kObjMsgBanjoAvatarInPhantomRegion);
            query.object = object;
            Common_util_82395100(world, &query, 391);
            int32_t inside = 0;
            if (query.wasAnswered)
            {
                inside = query.isInRegion;
            }
            else
            {
                WorldMessagePosition position;
                WorldMessage_Init(&position, kObjMsgObjectGetPosition);
                object->vf3(&position);
                if (objective->region &&
                    LevelShapes_FindByIdContainingPoint(&world->levelShapes, &position.position, objective->region, false))
                    continue;
            }
            if (inside)
                continue;
            if (objects == objective->objects)
            {
                --objective->objectsLeft;
                ForLocalPlayers([&](Profile* player) {
                    HudIndicators_Remove(objective->indicators, player, reinterpret_cast<Object*>(object), nullptr);
                });
            }
            else
            {
                --objective->secondObjectsLeft;
            }
            Array_RemoveElement(objects, it);
            --it;
            --end;
        }
    }
    const int32_t left = Common_util_82206CB0(entity) ? objective->objectsLeft : objective->secondObjectsLeft;
    if (left > 0)
        return 0;
    if (objective->region)
    {
        if (const LevelShape* const region = FindShape(world, objective->region))
        {
            const Vec4 position = region->center;
            ForLocalPlayers([&](Profile* player) {
                HudIndicators_Remove(objective->indicators, player, nullptr, &position);
            });
        }
    }
    return 1;
}

// 0x823DF4E0. Lets the region texture go and frees the lists.
void DataRef_821031C0(Objective* base)
{
    auto* const objective = static_cast<Objective0*>(base);
    ReleaseTexture(objective->regionTexture);
    if (objective->objects)
    {
        Mem_Free(objective->objects);
        objective->objects = nullptr;
    }
    if (objective->secondObjects)
    {
        Mem_Free(objective->secondObjects);
        objective->secondObjects = nullptr;
    }
}

// 0x823DF6E8. The first side's objects out of the region, times the points each.
int32_t DataRef_821031C4(Objective* base, Profile*)
{
    const auto* const objective = static_cast<const Objective0*>(base);
    return (objective->targetCount - objective->objectsLeft) * objective->scorePerObject;
}

// 0x823DF700
void DataRef_821031C8(Objective* base, Profile* player, int32_t* out)
{
    const auto* const objective = static_cast<const Objective0*>(base);
    out[Team(objective, player)] = (objective->targetCount - objective->objectsLeft) * objective->scorePerObject;
}

// 0x823DF558. Marks the region with indicator regionIndicator and the first side's objects with objectIndicator.
void DataRef_821031D0(Objective* base)
{
    auto* const objective = static_cast<Objective0*>(base);
    GameWorld* const world = objective->world;
    if (objective->region)
    {
        const LevelShape* const region = FindShape(world, objective->region);
        if (region && objective->indicators && objective->regionIndicator)
        {
            const Vec4 position = region->center;
            ForLocalPlayers([&](Profile* player) {
                HudIndicators_Add(world, objective->indicators, player, nullptr, &position, objective->regionIndicator, 1, 0,
                                  nullptr, false);
            });
        }
    }
    if (!objective->objectIndicator || !objective->indicators || !objective->objects)
        return;
    for (auto** it = Begin<WorldObject7FC>(objective->objects); it < End<WorldObject7FC>(objective->objects); ++it)
    {
        ForLocalPlayers([&](Profile* player) {
            HudIndicators_Add(world, objective->indicators, player, reinterpret_cast<Object*>(*it), nullptr,
                              objective->objectIndicator, 1, 0, nullptr, false);
        });
    }
}

// 0x823E7570, also kind 23's +0x08. Lets the region texture at 0x84 go.
void DataRef_821031D4(Objective* base)
{
    ReleaseTexture(static_cast<Objective0*>(base)->regionTexture);
}

// 0x823DF758. Drops the object from both sides' lists.
void DataRef_helper_823DF758(Objective0* objective, const void* object)
{
    Array* const lists[2] = {objective->objects, objective->secondObjects};
    int32_t* const counts[2] = {&objective->objectsLeft, &objective->secondObjectsLeft};
    for (uint32_t side = 0; side < 2; ++side)
    {
        Array* const objects = lists[side];
        if (!objects)
            continue;
        auto** end = End<WorldObject7FC>(objects);
        for (auto** it = Begin<WorldObject7FC>(objects); it < end; ++it)
        {
            if (*it != object)
                continue;
            if (objective->indicators)
            {
                ForLocalPlayers([&](Profile* player) {
                    HudIndicators_Remove(objective->indicators, player, reinterpret_cast<Object*>(*it), nullptr);
                });
            }
            --*counts[side];
            Array_RemoveElement(objects, it);
            --it;
            --end;
        }
    }
}

// 0x823DF6D0
void DataRef_821031D8(Objective* base, const WorldMessage* message)
{
    if (message->type == kObjMsgSceneAvatarRemoved)
        DataRef_helper_823DF758(static_cast<Objective0*>(base),
                                static_cast<const WorldMessageObject*>(message)->object);
}
} // namespace

// 0x823E7E90. A script cue doesn't start again while the 0xB64 block still has it.
bool WorldHook4_util_823E7E90(WorldLevel* level, GameWorld* world, int32_t index)
{
    const bool script = index == 4 || (index >= 21 && index <= 25);
    const bool sound = (index >= 0 && index <= 20 && index != 4 && index != 8) || index == 26;
    const uint32_t* const cue = &level->challengeCues[index].cueHash;
    if (sound)
    {
        void* const handle = Audio_PlayCueHash(cue, world->audioWorkspace, 1.0f);
        Common_util_822617F0(nullptr, cue, nullptr, nullptr, world->audioWorkspace, false, nullptr, 1.0f);
        return handle != nullptr;
    }
    if (!script || !*cue)
        return false;
    WorldMusic* const block = world->music;
    for (const MusicTrack& entry : block->tracks)
    {
        if (entry.isTaken && entry.cue == *cue)
            return false;
    }
    const int32_t played = ScriptCommand_util(block, cue, 1.0f, 0);
    level->playedCue = 1;
    return played != -1;
}

namespace
{
constexpr int32_t kCueObjectiveDone = 26;

// Kind 5: counts the frames the player's ride has the hasSpun flag the record picks.
// 0x823DC628
int32_t Unreferenced_823DC628(Objective* base, int32_t, GameWorld* world, Entity* entity, Profile* player,
                              float)
{
    auto* const objective = static_cast<Objective5*>(base);
    const uint32_t value = Session_LookupPlayerValue(player);
    if (Entity* const ride = entity->ride)
    {
        const int32_t flag = objective->countedFlag;
        if (flag && flag != 3)
        {
            if (ride->keepsSpinTime)
                ride->spinTimeLeft = 2.0f;
            else if (ride->spinTimeLeft != 0.0f)
                ride->spinTimeLeft = ride->spinTimeLeft - ride->frameTime <= 0.0f ? 0.0f : ride->spinTimeLeft - ride->frameTime;
            ride->keepsSpinTime = 0;
        }
        else if (ride->hasSpun[flag])
        {
            ++objective->counts[value];
        }
    }
    if (objective->counts[value] != objective->targetCount)
        return 0;
    if (world)
        WorldHook4_util_823E7E90(objective->level, world, kCueObjectiveDone);
    return 1;
}

// 0x823DC730
int32_t Unreferenced_823DC730(Objective* base, Profile* player)
{
    const auto* const objective = static_cast<const Objective5*>(base);
    return objective->counts[Session_LookupPlayerValue(player)] * objective->pointsPerCount;
}

// 0x823DC778
void Unreferenced_823DC778(Objective* base, Profile* player, int32_t* out)
{
    const auto* const objective = static_cast<const Objective5*>(base);
    out[Team(objective, player)] = objective->counts[Session_LookupPlayerValue(player)] * objective->pointsPerCount;
}

// Kind 10: the player's ride must carry enough blocks of the record's asset.
// 0x823E7D28. The ride is ride when the body's flags56 has bit 4, else targetVehicle while its editorCount is positive.
int32_t Unreferenced_823E7D28(Objective* base, int32_t, GameWorld* world, Entity* entity, Profile*, float)
{
    auto* const objective = static_cast<Objective10*>(base);
    objective->blockCount = 0;
    if (entity)
    {
        Entity* ride = nullptr;
        if ((entity->body->flags->flags56 & 4) && entity->ride)
            ride = entity->ride;
        else if (entity->targetVehicle && entity->targetVehicle->editorCount > 0)
            ride = entity->targetVehicle;
        if (ride)
        {
            for (const Entity_1498* it = ride->blocks; it < ride->blocksEnd; ++it)
            {
                if (Movie_SameAsset(&objective->blockAsset, &it->block->asset))
                    ++objective->blockCount;
            }
        }
    }
    if (objective->blockCount < objective->targetCount)
        return 0;
    if (world)
        WorldHook4_util_823E7E90(objective->level, world, kCueObjectiveDone);
    return 1;
}

// 0x823E7E30
int32_t Unreferenced_823E7E30(Objective* base, Profile*)
{
    const auto* const objective = static_cast<const Objective10*>(base);
    return objective->pointsPerBlock * objective->blockCount;
}

// 0x823E7E40
void Unreferenced_823E7E40(Objective* base, Profile* player, int32_t* out)
{
    const auto* const objective = static_cast<const Objective10*>(base);
    out[Team(objective, player)] = objective->pointsPerBlock * objective->blockCount;
}

// Slot functions several kinds share; each kind keeps the field they touch first or at the same place.
// 0x824E3AD0 does nothing; 0x826B9BC8 gives 0 and 0x826B9BD0 gives 1.
void Nothing(Objective*) {}
void NothingMessage(Objective*, const WorldMessage*) {}
void NothingEvent(Objective*, uint32_t, uint32_t) {}
void NothingPair(Objective*, Profile*, int32_t*) {}
int32_t UpdateNever(Objective*, int32_t, GameWorld*, Entity*, Profile*, float)
{
    return 0;
}
int32_t UpdateDone(Objective*, int32_t, GameWorld*, Entity*, Profile*, float)
{
    return 1;
}
int32_t ScoreNone(Objective*, Profile*)
{
    return 0;
}

// What the shared functions read: the list at 0x80 and the counts at 0x90 and 0x94.
struct ObjectiveList : Objective
{
    Array* objects; // 0x80
};

// 0x823E72C8. Scores nothing for the player's team.
void Unreferenced_823E72C8(Objective* base, Profile* player, int32_t* out)
{
    out[Team(base, player)] = 0;
}

// The kinds whose score is their count at 0x90 or 0x94; each kind gets its own copy for its native layout.
// 0x821B4398
template <typename T>
int32_t Object_GetField94(Objective* base, Profile*)
{
    return static_cast<T*>(base)->score;
}

// 0x823E14A8
template <typename T>
int32_t Get32_90(Objective* base, Profile*)
{
    return static_cast<T*>(base)->score;
}

// 0x823E0A60
template <typename T>
void Unreferenced_823E0A60(Objective* base, Profile* player, int32_t* out)
{
    out[Team(base, player)] = static_cast<T*>(base)->score;
}

// 0x823E6F60
template <typename T>
void Unreferenced_823E6F60(Objective* base, Profile* player, int32_t* out)
{
    out[Team(base, player)] = static_cast<T*>(base)->score;
}

// 0x823DFC78. Like 0x823E72C8, but through the level the kind keeps at 0x80.
void Unreferenced_823DFC78(Objective* base, Profile* player, int32_t* out)
{
    out[Team(base, player)] = 0;
}

// 0x823E0908. Frees the list at 0x80.
void Mem_Free_wrapper_823E0908(Objective* base)
{
    auto* const objective = static_cast<ObjectiveList*>(base);
    if (objective->objects)
    {
        Mem_Free(objective->objects);
        objective->objects = nullptr;
    }
}

// 0x823E09F0. Drops a removed avatar from the list at 0x80.
void Unreferenced_823E09F0(Objective* base, const WorldMessage* message)
{
    if (message->type != kObjMsgSceneAvatarRemoved)
        return;
    Array* const objects = static_cast<ObjectiveList*>(base)->objects;
    const void* const object = static_cast<const WorldMessageObject*>(message)->object;
    if (!objects)
        return;
    auto** end = End<WorldObject7FC>(objects);
    for (auto** it = Begin<WorldObject7FC>(objects); it < end; ++it)
    {
        if (*it == object)
        {
            Array_RemoveElement(objects, it);
            --it;
            --end;
        }
    }
}

// Kind 12: the player's ride must reach, or stay under, a speed. Each player value's state is 32 bytes at 0x90.
// 0x823E6FA8. Fast: 0.75 s at the speed, then with endsAtOnce clear it must drop back under; slow likewise reversed.
int32_t Unreferenced_823E6FA8(Objective* base, int32_t, GameWorld* world, Entity* entity, Profile* player,
                              float dt)
{
    auto* const objective = static_cast<Objective12*>(base);
    if (!entity || !(entity->body->flags->flags56 & 4))
        return 0;
    Entity* const ride = entity->ride;
    auto& state = objective->players[Session_LookupPlayerValue(player)];
    if (!ride)
    {
        state.followsRide = 0;
        return 0;
    }
    if (!state.followsRide)
    {
        state.timeAtSpeed = 0.0f;
        state.followsRide = 1;
        state.ridePosition = ride->position;
    }
    const Vec4 position = ride->position;
    const Vec4& velocity = ride->velocity;
    const float speed =
        std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z) * 2.237f;
    const float limit = objective->speedLimit;
    bool done = false;
    if (objective->needsFast)
    {
        if (speed < limit)
        {
            state.timeAtSpeed = 0.0f;
        }
        else
        {
            state.timeAtSpeed += dt;
            if (state.timeAtSpeed > 0.75f)
            {
                if (objective->endsAtOnce)
                    done = true;
                else
                    state.metFirstHalf = 1;
            }
        }
        if (state.metFirstHalf && speed <= objective->speedLimit)
            done = true;
    }
    else
    {
        if (speed <= limit)
        {
            if (objective->endsAtOnce)
                done = true;
            else
                state.metFirstHalf = 1;
        }
        if (state.metFirstHalf && speed > objective->speedLimit)
            done = true;
    }
    if (!done)
    {
        state.ridePosition = position;
        return 0;
    }
    Group8255A5E0(player);
    if (!objective->passesWhenDone)
        return 2;
    if (world)
        WorldHook4_util_823E7E90(objective->level, world, kCueObjectiveDone);
    return 1;
}

// 0x823E71B0. Hides each local player's speed dial.
void Unreferenced_823E71B0(Objective*)
{
    ForLocalPlayers([](Profile* player) { Group8255A5E0(player); });
}

// Kind 13: while the player's side has no flag, getting into a ride marks the player, and leaving it fails.
// 0x823E7200
int32_t Unreferenced_823E7200(Objective* base, int32_t, GameWorld*, Entity* entity, Profile* player, float)
{
    auto* const objective = static_cast<Objective13*>(base);
    const uint32_t value = Session_LookupPlayerValue(player);
    if (!entity || (Common_util_82206CB0(entity) ? objective->exemptsPlayers : objective->exemptsOthers))
        return 0;
    if ((entity->body->flags->flags56 & 4) && entity->ride)
    {
        if (!objective->wasInRide[value])
            objective->wasInRide[value] = 1;
    }
    else if (objective->wasInRide[value])
    {
        return 2;
    }
    return 0;
}

// Kind 17: a player marked once out of a ride fails when back in one with flag 8, or on foot with bit 0x80.
// 0x823E7320
int32_t Unreferenced_823E7320(Objective* base, int32_t, GameWorld*, Entity* entity, Profile* player, float)
{
    auto* const objective = static_cast<Objective17*>(base);
    const uint32_t value = Session_LookupPlayerValue(player);
    if (entity)
    {
        const uint8_t bits = entity->body->flags->flags56;
        const bool blocked = (bits & 4) ? entity->ride && (entity->ride->vehicleState & 8) : (bits & 0x80) != 0;
        if (blocked)
            return objective->wasOutOfRide[value] ? 2 : 0;
    }
    if (!objective->wasOutOfRide[value])
        objective->wasOutOfRide[value] = 1;
    return 0;
}

// Kind 18: done while isPass is set, else failed.
// 0x823D8ED8
int32_t Unreferenced_823D8ED8(Objective* base, int32_t, GameWorld*, Entity*, Profile*, float)
{
    return static_cast<Objective18*>(base)->isPass == 0 ? 2 : 1;
}

// Kind 19: drive long enough (targetTime) and far enough (targetDistance) without the ride's flags 1, 8 or 0x20.
// 0x823DF128. Each player value has its time and distance at 0x8C.
int32_t Unreferenced_823DF128(Objective* base, int32_t, GameWorld* world, Entity* entity, Profile* player,
                              float dt)
{
    auto* const objective = static_cast<Objective19*>(base);
    const uint32_t value = Session_LookupPlayerValue(player);
    float& time = objective->timesAndDistances[2 * value];
    float& distance = objective->timesAndDistances[2 * value + 1];
    Entity* const ride = entity && (entity->body->flags->flags56 & 4) ? entity->ride : nullptr;
    if (!ride || (ride->vehicleState & 0x29))
    {
        time = 0.0f;
        distance = 0.0f;
        return 0;
    }
    const Vec4& velocity = ride->velocity;
    const float speed = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z);
    time += dt;
    distance += speed * dt;
    bool done = true;
    if (objective->targetTime != 0.0f)
        done = time >= objective->targetTime;
    if (objective->targetDistance != 0.0f && distance < objective->targetDistance)
        done = false;
    if (!done)
        return 0;
    if (!objective->passesWhenDone)
        return 2;
    if (world)
        WorldHook4_util_823E7E90(objective->level, world, kCueObjectiveDone);
    return 1;
}
} // namespace

// 0x8255A5E0. Hides the player's speed dial.
void Group8255A5E0(Profile* player)
{
    MapScene* const scene = Common_util_822289D8(g_app->layoutStack, player);
    if (!scene)
        return;
    scene->targetSpeed = 0.0f;
    XuiElementSetShow(scene->speedTarget, 0);
    XuiElementSetShow(scene->speedTargetAlternate, 0);
}

namespace
{
// Kind 15: a dialog plays for the first side after delay seconds; its end decides.
// 0x823E0FC0. A dialog that ends, or that can't hold a pad unless its group is alone, gives endResult's result.
int32_t Unreferenced_823E0FC0(Objective* base, int32_t, GameWorld* world, Entity* entity, Profile* player,
                              float dt)
{
    auto* const objective = static_cast<Objective15*>(base);
    if (!Common_util_82206CB0(entity) || objective->isOver)
        return objective->result;
    DialogManager* const dialogs = world->level->dialogQueue;
    const int32_t id = objective->dialogId;
    if (id == -1)
    {
        objective->delay -= dt;
        if (objective->delay >= 0.0f)
            return 0;
        if (objective->dialog)
            objective->dialogId = Common_util_823F0890(dialogs, &objective->dialog, 0, player, "", 1, nullptr, 0, 0, 0,
                                                    0, 0, 0);
        if (objective->dialogId != -1)
            return 0;
        objective->result = 2;
        return 2;
    }
    Dialog* const dialog = Dialog_FindById(dialogs, id);
    bool over = dialog == nullptr;
    if (dialog)
    {
        if (!dialog->takesInput)
        {
            WorldLevel* const level = objective->level;
            const ObjectiveGroup* const group =
                level->gameRecords ? WorldHook4_util_825015F0(level, level->currentGroupId) : nullptr;
            if (!group || group->objectiveCount != 1)
                over = true;
        }
        if (dialog->lineIndex == -3)
        {
            over = Dialog_StopCurrent(dialogs, id);
            objective->dialogId = -1;
        }
    }
    if (!over)
        return 0;
    objective->isOver = 1;
    if (objective->endResult == 1)
    {
        objective->result = 1;
        return 1;
    }
    if (objective->endResult == 0)
    {
        objective->result = 2;
        return 2;
    }
    return 0;
}

// 0x823E1168. Stops the dialog and clears the queue's pending ones.
void Unreferenced_823E1168(Objective* base)
{
    auto* const objective = static_cast<Objective15*>(base);
    if (objective->dialogId == -1)
        return;
    DialogManager* const dialogs = objective->world->level->dialogQueue;
    Dialog_StopCurrent(dialogs, objective->dialogId);
    for (DialogQueueTimer& pending : dialogs->timers)
    {
        pending.dialogId = 0;
        pending.timeLeft = 0.0f;
    }
    objective->dialogId = -1;
}

// Kind 16: adds or removes level element groups for its run.
// 0x823D8D88
int32_t Unreferenced_823D8D88(Objective* base, int32_t, GameWorld*, Entity*, Profile*, float)
{
    return static_cast<Objective16*>(base)->isPass == 0 ? 2 : 1;
}

// Runs the level elements in the groups.
void AddGroups(GameWorld* world, uint32_t groups)
{
    World_util_82393060(world, world->elementLists->lowIds, world->elementLists->highIds, groups, 0, 0, false);
}

// Removes what the groups made: their objects, effects and indicators.
void RemoveGroups(GameWorld* world, uint32_t groups)
{
    ScriptCommand_util_823ACBD0(world, groups, 0, false);
    WorldHook2_util_823ACDD0(world, groups);
    if (HudIndicatorSet* const set = world->level->gameIndicators)
        WorldHook2_util_821ED900(set, groups);
}

// 0x823D8DA0
void Unreferenced_823D8DA0(Objective* base)
{
    auto* const objective = static_cast<Objective16*>(base);
    if (!objective->undoesAtEnd)
        return;
    if (objective->addsGroups)
        RemoveGroups(objective->world, objective->elementGroups);
    else
        AddGroups(objective->world, objective->elementGroups);
}

// 0x823D8E40
void Unreferenced_823D8E40(Objective* base)
{
    auto* const objective = static_cast<Objective16*>(base);
    if (objective->addsGroups)
        AddGroups(objective->world, objective->elementGroups);
    else
        RemoveGroups(objective->world, objective->elementGroups);
}

// The first world object of the type, or null.
WorldObject7FC* FindObjectOfType(const GameWorld* world, int32_t type)
{
    for (auto* it = InlineArray_Begin<WorldObjectEntry>(world->objects);
         it < InlineArray_End<WorldObjectEntry>(world->objects); ++it)
    {
        if (it->type == type)
            return it->object;
    }
    return nullptr;
}

// The world's condition list in use.
Array** Conditions(GameWorld* world)
{
    WorldScripts& block = world->scripts;
    return &block.stacks[block.stackIndex].conditions;
}

// Kind 20: waits on a type 16 script condition on an object type.
// 0x823E7728. Done once the queued copy has left the world's list.
int32_t Unreferenced_823E7728(Objective* base, int32_t, GameWorld* world, Entity*, Profile* player, float)
{
    auto* const objective = static_cast<Objective20*>(base);
    const Array* const conditions = *Conditions(world);
    for (const uint8_t* it = conditions->begin; it < conditions->end; it += conditions->elementSize)
    {
        if (reinterpret_cast<const ScriptCondition*>(it) == objective->queuedCondition)
            return 0;
    }
    if (objective->indicators && objective->objectIndicator)
    {
        WorldObject7FC* const object = FindObjectOfType(objective->world, objective->condition.firstArg.i);
        HudIndicators_Remove(objective->indicators, player, reinterpret_cast<Object*>(object), nullptr);
    }
    if (world)
        WorldHook4_util_823E7E90(objective->level, world, kCueObjectiveDone);
    return 1;
}

// 0x823E7820. Queues the condition and marks the first object of its type.
void Unreferenced_823E7820(Objective* base)
{
    auto* const objective = static_cast<Objective20*>(base);
    GameWorld* const world = objective->world;
    objective->queuedCondition = static_cast<ScriptCondition*>(ScriptCommand_util_82399A78(Conditions(world), &objective->condition));
    if (!objective->objectIndicator || !objective->indicators)
        return;
    WorldObject7FC* const object = FindObjectOfType(world, objective->condition.firstArg.i);
    ForLocalPlayers([&](Profile* player) {
        HudIndicators_Add(world, objective->indicators, player, reinterpret_cast<Object*>(object), nullptr,
                          objective->objectIndicator, 1, 0, nullptr, false);
    });
}

// Kind 25: the first side's score against a threshold.
// 0x823D93E0
int32_t Unreferenced_823D93E0(Objective* base, int32_t, GameWorld* world, Entity* entity, Profile* player,
                              float)
{
    auto* const objective = static_cast<Objective25*>(base);
    if (!Common_util_82206CB0(entity))
        return 0;
    const int32_t score = world->level->playerScores[Session_LookupPlayerValue(player)].score;
    const bool met = objective->needsAtLeast ? score >= objective->targetScore : score <= objective->targetScore;
    if (met)
        return objective->isPass == 0 ? 2 : 1;
    if (objective->waitsWhileUnmet)
        return 0;
    return objective->isPass != 0 ? 2 : 1;
}

// Kind 27: done at once; its start sets the level's clockStopped.
// 0x823E0C28
void Unreferenced_823E0C28(Objective* base)
{
    auto* const objective = static_cast<Objective27*>(base);
    objective->world->level->clockStopped = objective->stopsTime;
}

// Kind 31: never done; it sets the level entities' isStickReversed for its run.
void SetEntities1074(const Objective31* objective, int32_t value)
{
    WorldLevel* const level = objective->world->level;
    for (Entity** it = InlineArray_Begin<Entity*>(level->vehicles); it < InlineArray_End<Entity*>(level->vehicles); ++it)
        (*it)->isStickReversed = value;
}

// 0x823D8EF0
void Unreferenced_823D8EF0(Objective* base)
{
    const auto* const objective = static_cast<const Objective31*>(base);
    SetEntities1074(objective, objective->unk80 == 0);
}

// 0x823D8F40
void Unreferenced_823D8F40(Objective* base)
{
    const auto* const objective = static_cast<const Objective31*>(base);
    SetEntities1074(objective, objective->unk80);
}

// Kind 36: never done; it changes the world's gravityScale for its run.
// 0x823D8F88
void Unreferenced_823D8F88(Objective* base)
{
    const auto* const objective = static_cast<const Objective36*>(base);
    objective->world->gravityScale = objective->savedGravity;
    objective->world->gravityChanged = 1;
}

// 0x823D8FA0
void Unreferenced_823D8FA0(Objective* base)
{
    const auto* const objective = static_cast<const Objective36*>(base);
    objective->world->gravityScale = objective->gravity;
    objective->world->gravityChanged = 1;
}

// Kind 38: done after staying still long enough inside the region.
// 0x823E0AA8. The Xbox hands LevelShape_ContainsPoint a null region when none has the id.
int32_t Unreferenced_823E0AA8(Objective* base, int32_t, GameWorld* world, Entity* entity, Profile* player,
                              float dt)
{
    auto* const objective = static_cast<Objective38*>(base);
    const Vec4 position = entity->position;
    const LevelShape* const region = FindShape(world, objective->region);
    if (region && LevelShape_ContainsPoint(&position, region))
    {
        const Vec4& velocity = entity->velocity;
        const float speed = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z);
        if (speed < 1.0f)
        {
            float& time = objective->timesStill[Session_LookupPlayerValue(player)];
            time += dt;
            return time >= objective->stillTime ? 1 : 0;
        }
    }
    objective->timesStill[Session_LookupPlayerValue(player)] = 0.0f;
    return 0;
}

// 0x823E0BE0
void Unreferenced_823E0BE0(Objective* base)
{
    auto* const objective = static_cast<Objective38*>(base);
    if (objective->avatar)
    {
        Common_util_82384340(objective->avatar, 0);
        objective->avatar = nullptr;
    }
}

// Kind 39: once the full viewport scene 75 has gone, takes timePerCount off the player's time timePurchaseCount times.
// 0x823E3160
int32_t Unreferenced_823E3160(Objective* base, int32_t, GameWorld*, Entity*, Profile* player, float)
{
    auto* const objective = static_cast<Objective39*>(base);
    if (UIScene* const scene = entityStrategyJogger_util(kFullViewportScene75))
    {
        objective->wasViewportShown = 1;
        objective->viewportCount = static_cast<CommonShop*>(scene)->timePurchaseCount;
        return 0;
    }
    if (!objective->wasViewportShown)
        return 0;
    const float taken =
        static_cast<float>(static_cast<uint32_t>(objective->timePerCount * objective->viewportCount));
    float& value = objective->world->level->playerScores[Session_LookupPlayerValue(player)].time;
    const float left = value - taken;
    value = left > 0.0f ? left : 0.0f;
    return 1;
}

// 0x823E3240
void Unreferenced_823E3240(Objective* base)
{
    auto* const objective = static_cast<Objective39*>(base);
    if (objective->viewportAsset)
        IngameView_ShowFullViewport(g_app->layoutStack, &objective->viewportAsset, kFullViewportScene75,
                                    g_session.players[0]);
    else
        objective->wasViewportShown = 1;
}

// Kind 40: once the first side is done, shows or hides the score elements with shownNumber in them.
// 0x823E60E0
int32_t Unreferenced_823E60E0(Objective* base, int32_t, GameWorld* world, Entity* entity, Profile* player,
                              float)
{
    auto* const objective = static_cast<Objective40*>(base);
    if (!Common_util_82206CB0(entity))
        return 0;
    WorldLevel* const level = world->level;
    if (objective->clearsScores)
    {
        const uint32_t value = Session_LookupPlayerValue(player);
        for (uint32_t i = 0; i < level->objectiveGroupCount; ++i)
            level->objectiveGroups[i].scores[value] = 0;
    }
    const int32_t show = objective->showsScore;
    if (auto* const scene = static_cast<ChalScoreTime*>(WorldHook4_util_8225E4E8(g_app->layoutStack, player)))
    {
        for (const uint32_t offset : {0xC0u, 0x150u, 0xC4u, 0x154u, 0x168u})
            XuiElementSetShow(scene->elements[(offset - 0xC0) / 4], show);
    }
    const int32_t number = objective->shownNumber;
    if (auto* const scene = static_cast<ChalScoreTime*>(WorldHook4_util_8225E4E8(g_app->layoutStack, player)))
    {
        char16_t text[2048] = {};
        WString_Printf(text, 2048, u"%d", number);
        Common_util_82A25780(scene->elements[(0xC4 - 0xC0) / 4], text);
    }
    return 1;
}

// Kind 29: the penalties its objects report go on the level's addedTime and the award scenes.
constexpr int32_t kPenaltyObjectType = 398;
constexpr uint32_t kAchievement51 = 51;

// 0x823E0EA8. A start record whose 0x2EC is above 0 turns them into a bonus; the Xbox reads it with no start record.
void Group8221A350_823E0EA8(const Objective29* objective, int32_t count, float points)
{
    WorldLevel* const level = objective->world->level;
    float total = points == 0.0f ? objective->pointsPerPenalty * static_cast<float>(count) : static_cast<float>(count) * points;
    const Record* start = level->gameRecords;
    while (start && start->type != kRecordEnd && start->type != kRecordStart)
        start = NextRecord(start);
    if (start && start->type == kRecordStart && Float(start, 0x2EC) > 0.0f)
        total = -total;
    level->addedTime += total;
    ForLocalPlayers([&](Profile* player) {
        if (UIScene* const scene = IngameView_GetScoreTimeAwardScene(g_app->layoutStack, player))
            Group8221A350_825CBD30(static_cast<ScoreTimeAwardScene*>(scene), total);
    });
}

// 0x823E0C40. An object of type 398 with nothing to give in the carpark's game 5 part 2 keeps achievement 51 away.
int32_t Unreferenced_823E0C40(Objective* base, int32_t, GameWorld* world, Entity*, Profile*, float)
{
    auto* const objective = static_cast<Objective29*>(base);
    bool clean = true;
    bool seen = false;
    auto** end = End<WorldObject7FC>(objective->objects);
    for (auto** it = Begin<WorldObject7FC>(objective->objects); it < end; ++it)
    {
        WorldObject7FC* const object = *it;
        if (object->tag == kPenaltyObjectType)
            seen = true;
        WorldMessagePenaltyState message{};
        WorldMessage_Init(&message, kObjMsgObjectGetPenaltyState);
        message.pointsEach = 0.0f;
        message.penaltyCount = 1;
        object->vf3(&message);
        if (message.hasNoneYet)
        {
            if (object->tag == kPenaltyObjectType)
                clean = false;
        }
        else
        {
            Group8221A350_823E0EA8(objective, message.penaltyCount, message.pointsEach);
            if (!message.staysListed)
            {
                Array_RemoveElement(objective->objects, it);
                --it;
                --end;
            }
        }
    }
    if (g_loadedDlcCount > 0)
    {
        const AssetId* const game = &world->level->gameId;
        if (*game)
        {
            bool carpark = Movie_SameAsset(&g_benHurdleChallengeId, game);
            if (!carpark)
            {
                const AssetId part2 = AssetId_FromName("aid_challenge_banjoxdlc_carpark_act1_game5part2", 0);
                carpark = Movie_SameAsset(&part2, game);
            }
            if (carpark && seen && clean)
                Player_AwardAchievement(g_session.players[0], kAchievement51);
        }
    }
    return 0;
}

// 0x823E0DD0
void Unreferenced_823E0DD0(Objective* base)
{
    auto* const objective = static_cast<Objective29*>(base);
    if (objective->objects)
    {
        Mem_Free(objective->objects);
        objective->objects = nullptr;
    }
}

// 0x823E0E10. A removed object gives one penalty of the objective's points.
void Unreferenced_823E0E10(Objective* base, const WorldMessage* message)
{
    if (message->type != kObjMsgSceneAvatarRemoved)
        return;
    auto* const objective = static_cast<Objective29*>(base);
    const void* const object = static_cast<const WorldMessageObject*>(message)->object;
    if (!objective->objects)
        return;
    auto** end = End<WorldObject7FC>(objective->objects);
    for (auto** it = Begin<WorldObject7FC>(objective->objects); it < end; ++it)
    {
        if (*it == object)
        {
            Group8221A350_823E0EA8(objective, 1, 0.0f);
            Array_RemoveElement(objective->objects, it);
            --it;
            --end;
        }
    }
}

// Kind 6: enough of its objects destroyed, adding up their points.
constexpr uint32_t kDestructibleFlags = 0x30;
constexpr int32_t kPointsFromObject = -1;
constexpr int32_t kNeverDone = -1;

// 0x823DD030. Pops the points up over the spot as one of the world's digits, for 1 to 9.
void Unreferenced_helper_823DD030(GameWorld* world, int32_t points, Vec4 position)
{
    if (points <= 0 || points > 9)
        return;
    ModelInstance* const digit = world->objectHolder->digitModels[points];
    if (!digit)
        return;
    position.y += 2.0f;
    new ScorePopupEffect(world, digit, position);
}

// 0x823DCCC0
int32_t Unreferenced_823DCCC0(Objective* base, int32_t, GameWorld* world, Entity*, Profile*, float)
{
    auto* const objective = static_cast<Objective6*>(base);
    if (objective->targetCount == kNeverDone || objective->goneCount < objective->targetCount)
        return 0;
    if (world)
        WorldHook4_util_823E7E90(objective->level, world, kCueObjectiveDone);
    return 1;
}

void MarkDestructible(const Objective6* objective, WorldObject7FC* object)
{
    if (!objective->objectIndicator || !objective->indicators)
        return;
    ForLocalPlayers([&](Profile* player) {
        HudIndicators_Add(objective->world, objective->indicators, player, reinterpret_cast<Object*>(object), nullptr,
                          objective->objectIndicator, 1, 0, nullptr, false);
    });
}

// 0x823DCD20
void Unreferenced_823DCD20(Objective* base)
{
    auto* const objective = static_cast<Objective6*>(base);
    for (auto** it = Begin<WorldObject7FC>(objective->objects); it < End<WorldObject7FC>(objective->objects); ++it)
        MarkDestructible(objective, *it);
    if (!objective->targetCount)
        objective->targetCount = static_cast<int32_t>(End<WorldObject7FC>(objective->objects) -
                                                Begin<WorldObject7FC>(objective->objects));
}

void AddDestroyed(Objective6* objective, int32_t points, const Vec4& position, GameWorld* world)
{
    objective->score += points;
    if (objective->showsPoints)
        Unreferenced_helper_823DD030(world, points, position);
}

// 0x823DCDE8. Online, a removed object only counts while its player has isLocal set.
void Unreferenced_823DCDE8(Objective* base, const WorldMessage* message)
{
    auto* const objective = static_cast<Objective6*>(base);
    if (message->type == kObjMsgSceneAvatarInserted)
    {
        auto* const object = static_cast<WorldObject7FC*>(static_cast<const WorldMessageObject*>(message)->object);
        if (!(object->typeBits & kDestructibleFlags) || !objective->objects)
            return;
        *static_cast<WorldObject7FC**>(Array_Push(&objective->objects)) = object;
        MarkDestructible(objective, object);
    }
    else if (message->type == kObjMsgSceneAvatarRemoved)
    {
        auto* const object = static_cast<WorldObject7FC*>(static_cast<const WorldMessageObject*>(message)->object);
        bool counts = (object->typeBits & kDestructibleFlags) != 0;
        if (g_isOnline)
        {
            const Profile* const owner = reinterpret_cast<Entity*>(object)->onlineOwner;
            counts = counts && owner && owner->isLocal;
        }
        if (!counts || !objective->objects)
            return;
        for (auto** it = Begin<WorldObject7FC>(objective->objects); it < End<WorldObject7FC>(objective->objects); ++it)
        {
            if (*it != object)
                continue;
            if (objective->hasStarted)
            {
                int32_t points = objective->pointsEach;
                ++objective->goneCount;
                if (points == kPointsFromObject)
                {
                    WorldMessageScoreContribution reply{};
                    WorldMessage_Init(&reply, kObjMsgObjectGetScoreContribution);
                    object->vf3(&reply);
                    points = reply.points;
                }
                AddDestroyed(objective, points, reinterpret_cast<Entity*>(object)->position, object->world);
            }
            Array_RemoveElement(objective->objects, it);
            return;
        }
    }
    else if (message->type == kObjMsgBanjoChallengeDestroyedObject && objective->hasStarted)
    {
        const auto* const destroyed = static_cast<const WorldMessageDestroyedObject*>(message);
        int32_t points = objective->pointsEach;
        ++objective->goneCount;
        if (points == kPointsFromObject)
            points = destroyed->points;
        AddDestroyed(objective, points, destroyed->position, objective->world);
    }
}

void RemoveMarks(const Objective* objective, Object* object)
{
    ForLocalPlayers([&](Profile* player) {
        HudIndicators_Remove(objective->indicators, player, object, nullptr);
    });
}

// Kind 8: its blocks put on a vehicle of the asset.
// 0x823E3280
int32_t Unreferenced_823E3280(Objective* base, int32_t, GameWorld* world, Entity*, Profile*, float)
{
    auto* const objective = static_cast<Objective8*>(base);
    if (!objective->blocks)
        return 0;
    auto** end = End<VehicleBlock>(objective->blocks);
    for (auto** it = Begin<VehicleBlock>(objective->blocks); it < end; ++it)
    {
        for (const VehicleBlockPoint* part = (*it)->points; part < (*it)->pointsEnd; ++part)
        {
            if (!part->joinedBlock || !Movie_SameAsset(&part->joinedBlock->asset, &objective->vehicleAsset))
                continue;
            ++objective->attachedCount;
            RemoveMarks(objective, reinterpret_cast<Object*>(*it));
            if (world)
                WorldHook4_util_823E7E90(objective->level, world, kCueObjectiveDone);
            Array_RemoveElement(objective->blocks, it);
            --it;
            --end;
            break;
        }
    }
    if (objective->attachedCount < objective->blockCount)
        return 0;
    if (world)
        WorldHook4_util_823E7E90(objective->level, world, kCueObjectiveDone);
    return 1;
}

// 0x823E33A8. The Xbox reads the list even when setup 8 found no elements to make one.
void Unreferenced_823E33A8(Objective* base)
{
    auto* const objective = static_cast<Objective8*>(base);
    objective->attachedCount = 0;
    if (!objective->blocks)
        return;
    for (auto** it = Begin<VehicleBlock>(objective->blocks); it < End<VehicleBlock>(objective->blocks);
         ++it)
    {
        if (!objective->blockIndicator || !objective->indicators)
            continue;
        ForLocalPlayers([&](Profile* player) {
            HudIndicators_Add(objective->world, objective->indicators, player, reinterpret_cast<Object*>(*it), nullptr,
                              objective->blockIndicator, 1, 0, nullptr, false);
        });
    }
}

// 0x823E3448
int32_t Unreferenced_823E3448(Objective* base, Profile*)
{
    const auto* const objective = static_cast<const Objective8*>(base);
    return objective->attachedCount * objective->pointsEach;
}

// 0x823E3458
void Unreferenced_823E3458(Objective* base, Profile* player, int32_t* out)
{
    const auto* const objective = static_cast<const Objective8*>(base);
    out[Team(base, player)] = objective->attachedCount * objective->pointsEach;
}

// Kind 9: enough of its objects in the interact state that counts.
constexpr uint32_t kInteractStateRemoved = 2;

// Shows the object's indicators active or not, for each local player.
void ShowActive(const Objective9* objective, WorldObject7FC* object, int32_t active)
{
    WorldMessageIndicatorActive message{};
    WorldMessage_Init(&message, kObjMsgAvatarSetIndicatorActiveStatus);
    message.isActive = active;
    object->vf3(&message);
    ForLocalPlayers([&](Profile* player) {
        HudIndicatorEntry* const entry =
            Vehicle_util_821DB010(objective->indicators, player, reinterpret_cast<Object*>(object), nullptr);
        if (!entry)
            return;
        HologramEffect* const hologram = entry->hologram;
        entry->isHidden = active == 0;
        if (hologram && hologram->wantsShown != active)
        {
            hologram->wantsShown = active;
            Common_util_82529638(hologram);
        }
        if (entry->icon)
            Common_util_821DB0D8(player, entry->icon, active != 0);
    });
}

// 0x823E0620. Without keepsObjects a counted or removed object leaves the list; the Xbox builds message 61 for a
// leaving object but doesn't send it.
int32_t Unreferenced_823E0620(Objective* base, int32_t, GameWorld* world, Entity*, Profile*, float)
{
    auto* const objective = static_cast<Objective9*>(base);
    int32_t left = objective->objects ? static_cast<int32_t>(Array_Count(objective->objects)) : 0;
    if (objective->keepsObjects)
    {
        objective->stateCount = 0;
        objective->score = 0;
    }
    if (!left)
        return objective->targetCount ? 2 : 0;
    auto** end = End<WorldObject7FC>(objective->objects);
    for (auto** it = Begin<WorldObject7FC>(objective->objects); it < end; ++it)
    {
        WorldObject7FC* const object = *it;
        WorldMessageInteractState state{};
        WorldMessage_Init(&state, kObjMsgObjectGetInteractState);
        object->vf3(&state);
        const int32_t points = objective->pointsEach == kPointsFromObject ? state.points : objective->pointsEach;
        bool counted = false;
        bool remove = false;
        if (state.state == 0 || state.state == 1)
        {
            const bool counts = state.state == 0 ? objective->countsStateZero != 0 : objective->countsStateZero == 0;
            if (counts)
            {
                counted = true;
                ++objective->stateCount;
                objective->score += points;
                remove = !objective->keepsObjects;
            }
            else if (objective->pointsEach == kPointsFromObject)
            {
                objective->score += points;
            }
        }
        else if (state.state == kInteractStateRemoved)
        {
            remove = true;
        }
        if (remove)
        {
            RemoveMarks(objective, reinterpret_cast<Object*>(object));
            Array_RemoveElement(objective->objects, it);
            --left;
            --it;
            --end;
        }
        else if (objective->keepsObjects)
        {
            ShowActive(objective, object, !counted);
        }
    }
    const int32_t needed = objective->targetCount;
    if (!needed)
        return 0;
    if (objective->stateCount < needed)
        return needed - objective->stateCount > left ? 2 : 0;
    if (!objective->passesWhenDone)
        return 2;
    if (world)
        WorldHook4_util_823E7E90(objective->level, world, kCueObjectiveDone);
    return 1;
}

// 0x823E0948
void Unreferenced_823E0948(Objective* base)
{
    auto* const objective = static_cast<Objective9*>(base);
    if (objective->objectIndicator && objective->indicators && objective->objects)
    {
        for (auto** it = Begin<WorldObject7FC>(objective->objects); it < End<WorldObject7FC>(objective->objects); ++it)
        {
            ForLocalPlayers([&](Profile* player) {
                HudIndicators_Add(objective->world, objective->indicators, player, reinterpret_cast<Object*>(*it),
                                  nullptr, objective->objectIndicator, 1, 0, nullptr, false);
            });
        }
    }
    objective->stateCount = 0;
}

// Kind 14: fails once one of its objects with flag 0x40 touches the floor.
constexpr uint32_t kFloorFlag = 0x40;

// 0x823DF898
int32_t Unreferenced_823DF898(Objective* base, int32_t, GameWorld*, Entity*, Profile*, float)
{
    auto* const objective = static_cast<Objective14*>(base);
    if (!objective->objects)
        return 0;
    bool touched = false;
    for (auto** it = Begin<WorldObject7FC>(objective->objects); it < End<WorldObject7FC>(objective->objects); ++it)
    {
        WorldMessageContactingFloor message{};
        WorldMessage_Init(&message, kObjMsgObjectGetIsContactingFloor);
        (*it)->vf3(&message);
        if (message.isOnFloor && ((*it)->typeBits & kFloorFlag))
            touched = true;
    }
    return touched ? 2 : 0;
}

// Kind 37: its objects with flag 0x20 get grid boxes that follow them; fails once none are left.
constexpr uint32_t kBoxedFlag = 0x20;
constexpr int32_t kGridBoxKind = 4;

void MarkBoxed(const Objective37* objective, WorldObject7FC* object)
{
    if (!objective->objectIndicator || !objective->indicators)
        return;
    ForLocalPlayers([&](Profile* player) {
        HudIndicators_Add(objective->world, objective->indicators, player, reinterpret_cast<Object*>(object), nullptr,
                          objective->objectIndicator, 1, 0, nullptr, false);
    });
}

// 0x823E11E0
int32_t Unreferenced_823E11E0(Objective* base, int32_t, GameWorld*, Entity* entity, Profile*, float)
{
    auto* const objective = static_cast<Objective37*>(base);
    if (!Common_util_82206CB0(entity))
        return 0;
    for (auto** it = Begin<Entity>(objective->objects); it < End<Entity>(objective->objects); ++it)
    {
        Entity* const object = *it;
        if (TargetBox* const box = object->targetBox)
        {
            const Vec4 velocity = object->velocity;
            TargetShape shape{};
            Common_util_82237268(object, &shape);
            Common_util_8222BC70(box, &shape, &velocity);
        }
    }
    return Array_Count(objective->objects) ? 0 : 2;
}

// 0x823E1280
void Unreferenced_823E1280(Objective* base)
{
    auto* const objective = static_cast<Objective37*>(base);
    for (auto** it = Begin<WorldObject7FC>(objective->objects); it < End<WorldObject7FC>(objective->objects); ++it)
    {
        auto* const entity = reinterpret_cast<Entity*>(*it);
        if (!entity->targetBox)
        {
            TargetShape shape{};
            Common_util_821E37E8(entity, &shape);
            Common_util_823A0968(&(*it)->world->targets, entity, kGridBoxKind, 0, 0, &shape, 1, 1);
        }
        MarkBoxed(objective, *it);
    }
}

// 0x823E1368
void Unreferenced_823E1368(Objective* base)
{
    auto* const objective = static_cast<Objective37*>(base);
    objective->score = static_cast<int32_t>(Array_Count(objective->objects));
}

// 0x823E1388
void Unreferenced_823E1388(Objective* base, const WorldMessage* message)
{
    auto* const objective = static_cast<Objective37*>(base);
    if (message->type != kObjMsgSceneAvatarInserted && message->type != kObjMsgSceneAvatarRemoved)
        return;
    auto* const object = static_cast<WorldObject7FC*>(static_cast<const WorldMessageObject*>(message)->object);
    if (!(object->typeBits & kBoxedFlag) || !objective->objects)
        return;
    if (message->type == kObjMsgSceneAvatarInserted)
    {
        *static_cast<WorldObject7FC**>(Array_Push(&objective->objects)) = object;
        ++objective->objectCount;
        MarkBoxed(objective, object);
        return;
    }
    for (auto** it = Begin<WorldObject7FC>(objective->objects); it < End<WorldObject7FC>(objective->objects); ++it)
    {
        if (*it == object)
        {
            Array_RemoveElement(objective->objects, it);
            return;
        }
    }
}

// Kind 11: keeps a side's objects marked while their health is over downHealth; done once all are down.
ObjectHealthBadges* Badges(const Objective* objective)
{
    return objective->world->level->display->healthBadges;
}

// 0x823DC7E0
int32_t Unreferenced_823DC7E0(Objective* base, int32_t, GameWorld* world, Entity* entity, Profile* player,
                              float)
{
    auto* const objective = static_cast<Objective11*>(base);
    Array* const entries = Common_util_82206CB0(entity) ? objective->objects : objective->secondObjects;
    objective->healthLeft = 0;
    if (!entries)
        return 0;
    bool down = true;
    auto* const end = reinterpret_cast<Objective11Entry*>(entries->end);
    for (auto* entry = reinterpret_cast<Objective11Entry*>(entries->begin); entry < end; ++entry)
    {
        auto* const object = reinterpret_cast<Object*>(entry->object);
        WorldMessageHealth health{};
        WorldMessage_Init(&health, kObjMsgObjectGetHealth);
        entry->object->vf3(&health);
        if (health.health <= objective->downHealth)
        {
            if (entry->isMarked && player)
            {
                HudIndicators_Remove(objective->indicators, player, object, nullptr);
                if (objective->badgeTexture)
                    Common_util_825564F8(Badges(objective), object);
                entry->isMarked = 0;
            }
            continue;
        }
        down = false;
        objective->healthLeft -= static_cast<int32_t>((health.health - objective->downHealth) * -1000.0f);
        if (entry->isMarked)
            continue;
        if (player && objective->objectIndicator && objective->indicators)
            HudIndicators_Add(objective->world, objective->indicators, player, object, nullptr, objective->objectIndicator, 1, 0,
                              nullptr, false);
        if (objective->badgeTexture)
            Common_util_82556318(Badges(objective), object, &objective->badgeTexture);
        entry->isMarked = 1;
    }
    if (!down)
        return 0;
    if (!objective->passesWhenDone)
        return 2;
    if (world)
        WorldHook4_util_823E7E90(objective->level, world, kCueObjectiveDone);
    return 1;
}

// 0x823DC9F8, also kind 11's +0x1C.
void Unreferenced_823DC9F8(Objective* base)
{
    auto* const objective = static_cast<Objective11*>(base);
    if (objective->objects)
    {
        auto* const end = reinterpret_cast<Objective11Entry*>(objective->objects->end);
        for (auto* entry = reinterpret_cast<Objective11Entry*>(objective->objects->begin); entry < end; ++entry)
        {
            if (objective->badgeTexture)
                Common_util_825564F8(Badges(objective), reinterpret_cast<Object*>(entry->object));
        }
        Mem_Free(objective->objects);
        objective->objects = nullptr;
    }
    if (objective->secondObjects)
    {
        Mem_Free(objective->secondObjects);
        objective->secondObjects = nullptr;
    }
}

// 0x823DCA98
void Unreferenced_823DCA98(Objective* base)
{
    auto* const objective = static_cast<Objective11*>(base);
    if ((!objective->objectIndicator && !objective->badgeTexture) || !objective->objects)
        return;
    auto* const end = reinterpret_cast<Objective11Entry*>(objective->objects->end);
    for (auto* entry = reinterpret_cast<Objective11Entry*>(objective->objects->begin); entry < end; ++entry)
    {
        auto* const object = reinterpret_cast<Object*>(entry->object);
        ForLocalPlayers([&](Profile* player) {
            if (objective->objectIndicator && objective->indicators)
                HudIndicators_Add(objective->world, objective->indicators, player, object, nullptr, objective->objectIndicator, 1,
                                  0, nullptr, false);
        });
        if (objective->badgeTexture)
            Common_util_82556318(Badges(objective), object, &objective->badgeTexture);
        entry->isMarked = 1;
    }
}

// 0x823DCC10
void Unreferenced_helper_823DCC10(Objective11* objective, const void* object)
{
    for (Array* const entries : {objective->objects, objective->secondObjects})
    {
        if (!entries)
            continue;
        auto* end = reinterpret_cast<Objective11Entry*>(entries->end);
        for (auto* entry = reinterpret_cast<Objective11Entry*>(entries->begin); entry < end; ++entry)
        {
            if (entry->object != object)
                continue;
            Array_RemoveElement(entries, entry);
            --entry;
            --end;
        }
    }
}

// 0x823DCBA8
void Unreferenced_823DCBA8(Objective* base, const WorldMessage* message)
{
    if (message->type == kObjMsgSceneAvatarRemoved)
        Unreferenced_helper_823DCC10(static_cast<Objective11*>(base),
                                     static_cast<const WorldMessageObject*>(message)->object);
}

// 0x823DCBC0
int32_t Get32_9C(Objective* base, Profile*)
{
    return static_cast<Objective11*>(base)->healthLeft;
}

// 0x823DCBC8
void Unreferenced_823DCBC8(Objective* base, Profile* player, int32_t* out)
{
    out[Team(base, player)] = static_cast<Objective11*>(base)->healthLeft;
}

// Kind 22: the player's ride adds up its skidLength while in the region.
// The marker's spot: a region of type 2 or under gives its center; the Xbox leaves it unset for the rest.
Vec4 RegionMark(const LevelShape* region)
{
    return region->type <= 2 ? region->center : Vec4{};
}

// 0x823E6428. The Xbox reads the region even when none has the id.
void Unreferenced_helper_823E6428(const Objective22* objective)
{
    const LevelShape* const region = objective->region ? FindShape(objective->world, objective->region) : nullptr;
    if (!region)
        return;
    const Vec4 position = RegionMark(region);
    ForLocalPlayers([&](Profile* player) {
        HudIndicators_Remove(objective->indicators, player, nullptr, &position);
    });
}

// 0x823E6228
int32_t Unreferenced_823E6228(Objective* base, int32_t, GameWorld*, Entity* entity, Profile* player, float)
{
    auto* const objective = static_cast<Objective22*>(base);
    const uint32_t value = Session_LookupPlayerValue(player);
    if (!entity || !(entity->body->flags->flags56 & 4))
        return 0;
    const Entity* const ride = entity->ride;
    if (!ride)
        return 0;
    const float amount = ride->skidLength;
    if (amount == 0.0f)
        return 0;
    const Vec4 position = ride->position;
    if (!objective->region ||
        !LevelShapes_FindByIdContainingPoint(&objective->world->levelShapes, &position, objective->region, 1))
        return 0;
    objective->totals[value] += amount;
    if (objective->totals[value] <= objective->targetTotal)
        return 0;
    Unreferenced_helper_823E6428(objective);
    return 1;
}

// 0x823E6300
void Unreferenced_823E6300(Objective* base)
{
    auto* const objective = static_cast<Objective22*>(base);
    if (objective->region)
    {
        const LevelShape* const region = FindShape(objective->world, objective->region);
        if (region && objective->indicators && objective->regionIndicator)
        {
            const Vec4 position = RegionMark(region);
            ForLocalPlayers([&](Profile* player) {
                HudIndicators_Add(objective->world, objective->indicators, player, nullptr, &position, objective->regionIndicator,
                                  1, 0, nullptr, false);
            });
        }
    }
    for (float& amount : objective->totals)
        amount = 0.0f;
}

// 0x823E6408, also kind 22's +0x1C.
void Unreferenced_823E6408(Objective* base)
{
    auto* const objective = static_cast<Objective22*>(base);
    if (objective->regionTexture)
    {
        objective->regionTexture->isStopped = 1;
        objective->regionTexture = nullptr;
    }
}

// Kind 26: counts its objects' contacts per player and can send the player's ride after one.
// Lets the ride go and drops the raised count, as the update and the end do.
void ReleaseRaised(Entity*& raised)
{
    if (!raised)
        return;
    --raised->body->noInputCount;
    raised = nullptr;
}

// 0x823DC008
int32_t Unreferenced_823DC008(Objective* base, int32_t, GameWorld*, Entity* entity, Profile* player, float dt)
{
    auto* const objective = static_cast<Objective26*>(base);
    const uint32_t value = Session_LookupPlayerValue(player);
    const uint32_t slot = Player_SlotFromController(player);
    if (objective->endsOnCount)
    {
        const int32_t count = objective->counts[slot];
        if (objective->endsAboveLimit ? count > objective->countLimit : count < objective->countLimit)
            return objective->isPass ? 1 : 2;
    }
    float& wait = objective->waitsLeft[slot];
    wait = std::max(wait - dt, 0.0f);
    Entity* const target = objective->target;
    if (!target)
        return 0;
    const float dx = target->position.x - entity->position.x;
    const float dz = target->position.z - entity->position.z;
    const Vec4& velocity = target->velocity;
    const float speed = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z);
    if (objective->followsTarget ||
        (objective->unk9C != 0.0f && std::sqrt(dz * dz + dx * dx) > 20.0f && speed > 10.0f))
    {
        PlayerCamera* const ride = entity->camera;
        ride->requestedMode = 7;
        ride->requestedDistance = 32;
        ride->standInTarget = target;
        if (!objective->lockedEntities[value])
        {
            ++entity->body->noInputCount;
            objective->lockedEntities[value] = entity;
        }
        objective->followsTarget = 1;
    }
    if (objective->followsTarget && speed < objective->targetStopSpeed && wait == 0.0f)
    {
        ReleaseRaised(objective->lockedEntities[value]);
        objective->target = nullptr;
        PlayerCamera* const ride = entity->camera;
        ride->viewJumped = 1;
        ride->modeJumped = 1;
        ride->requestedMode = 7;
        ride->requestedDistance = 1;
        ride->standInTarget = nullptr;
        objective->followsTarget = 0;
    }
    return 0;
}

// 0x823DC228
void Unreferenced_823DC228(Objective* base)
{
    auto* const objective = static_cast<Objective26*>(base);
    for (Entity*& raised : objective->lockedEntities)
        ReleaseRaised(raised);
    if (objective->objects)
    {
        Mem_Free(objective->objects);
        objective->objects = nullptr;
    }
}

// Online, the local player whose contact it was, or null when it isn't one of ours.
Profile* ContactPlayer(Entity* toucher)
{
    if (!toucher || !toucher->netObject)
        return nullptr;
    MultiplayerObject* const net = toucher->netObject;
    const uint16_t kind = net->vf14();
    if (kind == 8)
        return NetObj_IsLocal(net) ? toucher->player : nullptr;
    if (kind != 9)
        return nullptr;
    const Entity_1220* part = toucher->parts;
    while (part < toucher->partsEnd && part->kind != 2)
        ++part;
    // The Xbox reads past a null part when the entity has none of kind 2.
    const Entity* const owner = part < toucher->partsEnd && part->block ? part->block->firstRider : nullptr;
    if (owner)
        return NetObj_IsLocal(owner->netObject) ? owner->player : nullptr;
    Profile* const rider = toucher->ownerPlayer;
    return rider && rider->isLocal ? rider : nullptr;
}

// 0x823DC450. Online, a contact counts only for a local player.
void Unreferenced_helper_823DC450(Objective26* objective, const Entity* object, Entity* toucher, int32_t forced)
{
    for (auto** it = Begin<Entity>(objective->objects); it < End<Entity>(objective->objects); ++it)
    {
        if (*it != object)
            continue;
        Profile* const player = g_isOnline ? ContactPlayer(toucher) : g_session.players[0];
        if (g_isOnline && !player)
            return;
        const uint32_t slot = Player_SlotFromController(player);
        if (forced || objective->followsTarget || objective->waitsLeft[slot] != 0.0f)
        {
            if (!objective->onlyForcedInWait || forced)
                ++objective->counts[slot];
        }
        else
        {
            ++objective->counts[slot];
            if (objective->unk9C != 0.0f)
                objective->target = *it;
            objective->waitsLeft[slot] = objective->waitAfterCount;
        }
        return;
    }
}

// 0x823DC2A8
void Unreferenced_823DC2A8(Objective* base, const WorldMessage* message)
{
    auto* const objective = static_cast<Objective26*>(base);
    if (message->type == kObjMsgSceneAvatarInserted)
    {
        auto* const object = static_cast<WorldObject7FC*>(static_cast<const WorldMessageObject*>(message)->object);
        if ((object->typeBits & 0xC0000) && objective->objects)
            *static_cast<WorldObject7FC**>(Array_Push(&objective->objects)) = object;
    }
    else if (message->type == kObjMsgSceneAvatarRemoved)
    {
        const void* const object = static_cast<const WorldMessageObject*>(message)->object;
        if (objective->objects)
        {
            auto** end = End<Entity>(objective->objects);
            for (auto** it = Begin<Entity>(objective->objects); it < end; ++it)
            {
                if (*it != object)
                    continue;
                Array_RemoveElement(objective->objects, it);
                --it;
                --end;
            }
        }
        for (Entity*& raised : objective->lockedEntities)
        {
            if (raised == object)
                raised = nullptr;
        }
    }
    else if (message->type == kObjMsgBanjoChallengeContactedObject)
    {
        const auto* const contact = static_cast<const WorldMessageContactedObject*>(message);
        objective->unk9C = static_cast<float>(contact->unk10);
        if (objective->objects)
            Unreferenced_helper_823DC450(objective, contact->detector, contact->toucher, contact->unk08);
    }
}

// 0x823DC3B0
int32_t Unreferenced_823DC3B0(Objective* base, Profile* player)
{
    const auto* const objective = static_cast<Objective26*>(base);
    return objective->counts[Player_SlotFromController(player)] * objective->pointsPerCount;
}

// 0x823DC3F0
void Unreferenced_823DC3F0(Objective* base, Profile* player, int32_t* out)
{
    const auto* const objective = static_cast<Objective26*>(base);
    out[Team(base, player)] = objective->counts[Player_SlotFromController(player)] * objective->pointsPerCount;
}

// Kind 30: skittles; done once enough are down and, holding the ride, it has settled.
// Holds the player's ride and sets the level's flags for them, once a value.
void HoldRide(Objective30* objective, Entity* entity, Profile* player, uint32_t value)
{
    if (!Common_util_82206CB0(entity) || objective->wasHit)
        return;
    objective->wasHit = 1;
    if (!objective->holdsPlayer || objective->lockedEntities[value])
        return;
    ++entity->body->noInputCount;
    Unreferenced_shared_824FF0A8(objective->level, player, 1);
    Unreferenced_shared_824FF118(objective->level, player, 1);
    objective->lockedEntities[value] = entity;
}

// Whether enough are down: targetCount of them, or with none set all.
bool SkittlesDown(const Objective30* objective)
{
    if (objective->targetCount)
        return objective->downCount >= objective->targetCount;
    return objective->objects && objective->objects->begin == objective->objects->end;
}

// 0x823E64F0
int32_t Unreferenced_823E64F0(Objective* base, int32_t, GameWorld*, Entity* entity, Profile* player, float dt)
{
    auto* const objective = static_cast<Objective30*>(base);
    const uint32_t value = Session_LookupPlayerValue(player);
    if (objective->objects)
    {
        auto** end = End<WorldObject7FC>(objective->objects);
        for (auto** it = Begin<WorldObject7FC>(objective->objects); it < end; ++it)
        {
            WorldMessageSkittleState state{};
            WorldMessage_Init(&state, kObjMsgObjectGetSkittleState);
            (*it)->vf3(&state);
            if (state.state == 1)
            {
                HoldRide(objective, entity, player, value);
                continue;
            }
            if (state.state != 2)
                continue;
            HoldRide(objective, entity, player, value);
            objective->waitLeft = objective->waitAfterFall;
            ++objective->downCount;
            int32_t points = objective->pointsEach;
            if (!points)
            {
                WorldMessageScoreContribution reply{};
                WorldMessage_Init(&reply, kObjMsgObjectGetScoreContribution);
                (*it)->vf3(&reply);
                points = reply.points;
            }
            objective->score += points;
            Array_RemoveElement(objective->objects, it);
            --it;
            --end;
        }
    }
    if (!objective->wasHit)
        return 0;
    objective->waitLeft -= dt;
    if (!objective->holdsPlayer)
        return SkittlesDown(objective) ? 1 : 0;

    const LevelElementLists* const lists = objective->world->elementLists;
    if (const uint16_t id = LevelElements_FindIdByType(lists, 1, false, objective->level->gameRef, false))
    {
        const LevelElement* const element = LevelElements_FindById(lists, id);
        const float angles[3] = {-element->anglesAndScale[0], element->anglesAndScale[1] + 3.1415927f, element->anglesAndScale[2]};
        base->elementPosition = Vec4{element->position[0], element->position[1], element->position[2], 0.0f};
        base->hasElementPlacement = 1;
        base->elementRotation = Quat_Normalize(Quat_FromEuler(angles));
        base->playerBody = entity->body;
    }
    if (entity)
    {
        const Vec4 motion = Common_util_8227C4F0(&entity->body->velocityHistory, 25);
        if (std::sqrt(motion.x * motion.x + motion.y * motion.y + motion.z * motion.z) > 0.2f)
            return 0;
    }
    if (objective->waitLeft > 0.0f)
        return 0;
    if (objective->lockedEntities[value])
    {
        --entity->body->noInputCount;
        Unreferenced_shared_824FF0A8(objective->level, player, 0);
        Unreferenced_shared_824FF118(objective->level, player, 0);
        objective->lockedEntities[value] = nullptr;
    }
    return SkittlesDown(objective) ? 1 : 2;
}

// Lets each held ride go.
void ReleaseRides(Objective30* objective)
{
    for (Entity*& raised : objective->lockedEntities)
    {
        if (!raised)
            continue;
        --raised->body->noInputCount;
        Unreferenced_shared_824FF0A8(objective->level, raised->player, 0);
        Unreferenced_shared_824FF118(objective->level, raised->player, 0);
        raised = nullptr;
    }
}

// 0x823E6DA8
void Unreferenced_823E6DA8(Objective* base)
{
    auto* const objective = static_cast<Objective30*>(base);
    if (objective->holdsPlayer)
        ReleaseRides(objective);
    if (objective->objects)
    {
        Mem_Free(objective->objects);
        objective->objects = nullptr;
    }
}

// 0x823E6E40
void Unreferenced_823E6E40(Objective* base)
{
    auto* const objective = static_cast<Objective30*>(base);
    if (objective->holdsPlayer)
        ReleaseRides(objective);
}

// 0x823E6EC8
void Unreferenced_823E6EC8(Objective* base, const WorldMessage* message)
{
    auto* const objective = static_cast<Objective30*>(base);
    if (message->type != kObjMsgSceneAvatarRemoved)
        return;
    const void* const object = static_cast<const WorldMessageObject*>(message)->object;
    if (objective->objects)
    {
        auto** end = End<WorldObject7FC>(objective->objects);
        for (auto** it = Begin<WorldObject7FC>(objective->objects); it < end; ++it)
        {
            if (*it != object)
                continue;
            Array_RemoveElement(objective->objects, it);
            --it;
            --end;
        }
    }
    for (Entity*& raised : objective->lockedEntities)
    {
        if (raised == object)
            raised = nullptr;
    }
}

// Kind 35: gives the player score, with onlyForWinner only when the game object names their team or value the winner.
// 0x823DF930
int32_t Unreferenced_823DF930(Objective* base, int32_t, GameWorld*, Entity*, Profile* player, float)
{
    auto* const objective = static_cast<Objective35*>(base);
    const uint32_t value = Session_LookupPlayerValue(player);
    if (objective->onlyForWinner)
    {
        uint32_t fields[15] = {};
        Unreferenced_helper_823D7EA8(&LevelGameFields(objective->gameLevel->netGame)->awardPoints, fields);
        const uint32_t mine = Multiplayer_IsTeamGame()
                                  ? static_cast<uint32_t>(objective->gameLevel->players[value].side)
                                  : value;
        if (fields[2] != mine)
            return 1;
    }
    objective->givenScores[value] = objective->score;
    return 1;
}

// 0x823DFA00
int32_t Unreferenced_823DFA00(Objective* base, Profile* player)
{
    return static_cast<Objective35*>(base)->givenScores[Session_LookupPlayerValue(player)];
}

// 0x823DFA40
void Unreferenced_823DFA40(Objective* base, Profile* player, int32_t* out)
{
    const auto* const objective = static_cast<Objective35*>(base);
    const uint32_t value = Session_LookupPlayerValue(player);
    out[objective->gameLevel->players[value].side] = objective->givenScores[value];
}

// An object or entity is local by its net object, or by isLocal without one.
template <typename T>
bool IsLocal(const T* object)
{
    return object->netObject ? NetObj_IsLocal(object->netObject) : object->isLocal != 0;
}

// Kind 32: once loaded, seats each player in their vehicle, resets it and waits for its net object to settle.
// Lets the start's transition hold go, once.
void ReleaseHold(Objective32* objective)
{
    if (!Game_IsLoading() || !objective->tookTransitionHold || objective->releasedHold)
        return;
    if (g_transitionHolds-- == 1)
        Transitions_RestoreAfterHold();
    objective->releasedHold = 1;
}

// 0x823DFCD0. The Xbox writes the seat's ejectsRider without checking that the player has one.
int32_t Unreferenced_823DFCD0(Objective* base, int32_t, GameWorld*, Entity* entity, Profile* player, float)
{
    auto* const objective = static_cast<Objective32*>(base);
    const WorldLevel* const level = base->level;
    if (objective->settledCount >= level->sessionPlayerCount)
        ReleaseHold(objective);
    else if (Game_IsLoading())
    {
        const uint32_t value = Session_LookupPlayerValue(player);
        if (!objective->isSettled[value])
        {
            const ChallengePlayer& placed = objective->gameLevel->players[value];
            Entity* const vehicle = placed.vehicle;
            Entity_C40* const seat = entity->seat;
            const bool seated = seat && Common_util_82617388(seat) == placed.seatKind;
            if (entity->ride == vehicle && seated)
            {
                MultiplayerObject* const net = vehicle->netObject;
                if (objective->wasVehicleReset[value])
                {
                    if (!net || !net->isResetting)
                    {
                        objective->isSettled[value] = 1;
                        ++objective->settledCount;
                    }
                }
                else
                {
                    Unreferenced_helper_825D9EB0(vehicle);
                    Unreferenced_helper_825F32A8(vehicle);
                    if (net)
                    {
                        NetObj_WriteStateBits(net, false, true, false, false);
                        net->isResetting = 1;
                        net->hasSignalledWarp = 0;
                    }
                    objective->wasVehicleReset[value] = 1;
                }
            }
            else if (entity->ride)
            {
                if (seat)
                    seat->ejectsRider = 1;
            }
            else if (IsLocal(vehicle))
                banjoactorNetObjVDTStateDriveVehicle_util_825F6540(vehicle, entity, placed.seatKind, nullptr, 1);
            else if (vehicle->netObject)
                Common_util_8267F188(vehicle->netObject);
        }
    }
    if (!Transitions_IsIdle())
        return 0;
    return objective->settledCount >= level->sessionPlayerCount ? 1 : 0;
}

// 0x823DFF00
void Unreferenced_823DFF00(Objective* base)
{
    ReleaseHold(static_cast<Objective32*>(base));
}

// 0x823DFF70
void Unreferenced_823DFF70(Objective* base)
{
    auto* const objective = static_cast<Objective32*>(base);
    WorldLevel* const level = base->level;
    if (level->playedCue)
    {
        WorldMusic* const block = base->world->music;
        Common_util_823A0040(block, block->musicStack, &block->musicDepth);
        level->playedCue = 0;
    }
    Transitions_Begin(0, 0);
    objective->tookTransitionHold = 1;
    Common_util_82383B88(&base->world->holds, 0xFFFF, 0);
    level->unk20A0 = 0;
}

// 0x823DFFE8
void Unreferenced_823DFFE8(Objective* base)
{
    Common_util_82383B88(&base->world->holds, 0xFFFF, 1);
    ReleaseHold(static_cast<Objective32*>(base));
    base->level->unk20A0 = 1;
}

// 0x823E0080
void Unreferenced_823E0080(Objective* base, Profile* player, int32_t* out)
{
    const auto* const objective = static_cast<Objective32*>(base);
    out[objective->gameLevel->players[Session_LookupPlayerValue(player)].side] = 0;
}

// Kind 23: a vehicle that leaves the region is damaged and its seats emptied; the player's own fails it.
// 0x823E73D8
int32_t Unreferenced_823E73D8(Objective* base, int32_t, GameWorld* world, Entity*, Profile* player, float)
{
    auto* const objective = static_cast<Objective23*>(base);
    const Entity* const mine = world->level->players[Session_LookupPlayerValue(player)].vehicle;
    if (!mine)
        return 0;
    for (auto* entry = InlineArray_Begin<Objective23Entry>(objective->vehicles);
         entry < InlineArray_End<Objective23Entry>(objective->vehicles); ++entry)
    {
        Entity* const vehicle = entry->vehicle;
        const Vec4 position = vehicle->position;
        const bool inside =
            LevelShapes_FindByIdContainingPoint(&objective->world->levelShapes, &position, objective->region, 0) != nullptr;
        if (entry->isInRegion && !inside)
        {
            for (const Entity_1498* block = vehicle->blocks; block < vehicle->blocksEnd; ++block)
            {
                if (!(block->flags & 8))
                    continue;
                auto* const seat = reinterpret_cast<Entity_C40*>(block->block);
                const Entity* const rider = seat->firstRider;
                if (rider && Common_util_82206CB0(rider) && IsLocal(rider))
                    seat->ejectsRider = 1;
            }
            if (IsLocal(vehicle))
            {
                Vehicle_ApplyDamage(vehicle, vehicle->healthShare * vehicle->maxHealth, nullptr, false);
                if (vehicle->netObject)
                    vehicle->netObject->mustWreck = 1;
            }
        }
        entry->isInRegion = inside;
        if (!inside && vehicle == mine)
            return 2;
    }
    return 0;
}

// 0x823E7590
void Unreferenced_823E7590(Objective* base)
{
    auto* const objective = static_cast<Objective23*>(base);
    ReleaseTexture(objective->regionTexture);
    InlineArray_Free(&objective->vehicles);
}

// 0x823E75B8
void Unreferenced_823E75B8(Objective* base, const WorldMessage* message)
{
    auto* const objective = static_cast<Objective23*>(base);
    if (message->type != kObjMsgSceneAvatarRemoved)
        return;
    const void* const object = static_cast<const WorldMessageObject*>(message)->object;
    auto* end = InlineArray_End<Objective23Entry>(objective->vehicles);
    for (auto* entry = InlineArray_Begin<Objective23Entry>(objective->vehicles); entry < end; ++entry)
    {
        if (entry->vehicle != object)
            continue;
        InlineArray_Remove(&objective->vehicles, entry);
        --entry;
        --end;
    }
}

// Kind 33: for the first player, sends each local object's state bits and is done once all have settled.

// 0x823DFA98
int32_t Unreferenced_823DFA98(Objective* base, int32_t, GameWorld*, Entity*, Profile* player, float)
{
    auto* const objective = static_cast<Objective33*>(base);
    if (player != g_session.players[0])
        return 1;
    if (!WorldHook4_util_82353878())
        return 0;
    bool done = true;
    for (auto* entry = InlineArray_Begin<Objective33Entry>(objective->objects);
         entry < InlineArray_End<Objective33Entry>(objective->objects); ++entry)
    {
        WorldObject7FC* const object = entry->object;
        MultiplayerObject* const net = object->netObject;
        if (!IsLocal(object))
        {
            if (net)
                Common_util_8267F188(net);
        }
        else if (entry->wasResetSent)
        {
            if (!net || !net->isResetting)
                entry->hasReset = 1;
        }
        else
        {
            if (net)
            {
                NetObj_WriteStateBits(net, false, true, true, false);
                net->isResetting = 1;
                net->hasSignalledWarp = 0;
            }
            entry->wasResetSent = 1;
        }
        done = done && entry->hasReset;
    }
    return done ? 1 : 0;
}

// 0x823DFBD8
void Unreferenced_823DFBD8(Objective* base)
{
    InlineArray_Free(&static_cast<Objective33*>(base)->objects);
}

// 0x823DFBE0
void Unreferenced_823DFBE0(Objective* base)
{
    static_cast<Objective33*>(base)->startTime = WorldHook4_util_823D5610(Common_util_823D5520());
}

// 0x823DFC18
void Unreferenced_823DFC18(Objective* base, const WorldMessage* message)
{
    auto* const objective = static_cast<Objective33*>(base);
    if (message->type != kObjMsgSceneAvatarRemoved)
        return;
    const void* const object = static_cast<const WorldMessageObject*>(message)->object;
    auto* end = InlineArray_End<Objective33Entry>(objective->objects);
    for (auto* entry = InlineArray_Begin<Objective33Entry>(objective->objects); entry < end; ++entry)
    {
        if (entry->object != object)
            continue;
        InlineArray_Remove(&objective->objects, entry);
        --entry;
        --end;
    }
}

// Kind 28: counts lives or kills per player value; online the brawl objects' net objects carry its settings.
// 0x823DD120
void InlineArray_Init_thunk_823DD120(Objective* base)
{
    InlineArray_Init(&static_cast<Objective28*>(base)->objects, kPointerSize, 8, 0);
}

// 0x823DD138
int32_t Unreferenced_823DD138(Objective* base, int32_t, GameWorld* world, Entity*, Profile* player, float)
{
    auto* const objective = static_cast<Objective28*>(base);
    const uint32_t value = Session_LookupPlayerValue(player);
    const Entity* const vehicle = world->level->players[value].vehicle;
    if (!vehicle)
        return 0;
    Objective28Lives& lives = objective->playerLives[value];
    const bool destroyed = vehicle->healthShare == 0.0f;
    if (!lives.wasDestroyed && destroyed)
    {
        if (objective->addsLives)
            lives.count += objective->livesStep;
        else if (lives.count >= objective->livesStep)
            lives.count -= objective->livesStep;
    }
    lives.wasDestroyed = destroyed;
    if (!objective->countsLives)
        return 0;
    if (g_isOnline)
    {
        if (MultiplayerObject* const net = NetPlayer_FindBySlot(static_cast<int32_t>(value)))
            NetField_SetByteInRange(&SlavePlayerFields(net)->livesCount, lives.count);
    }
    if (!objective->failsWithoutLives)
        return 0;
    return lives.count ? 0 : 2;
}

// 0x823DD288. The Xbox doesn't check that each object has a net object.
void Unreferenced_823DD288(Objective* base)
{
    auto* const objective = static_cast<Objective28*>(base);
    if (!g_isOnline)
        return;
    for (Entity** it = InlineArray_Begin<Entity*>(objective->objects); it < InlineArray_End<Entity*>(objective->objects);
         ++it)
    {
        MultiplayerObject* const net = (*it)->netObject;
        if (!net)
            continue;
        net->creditsKiller = 1;
        net->keptInRegion = 1;
        net->outsideTime = 0;
        net->damageInterval = objective->damageInterval;
        net->outsideDamage = objective->outsideDamage;
        net->region = objective->region;
        net->wasInRegion = 1;
        net->wrecksDestroyed = objective->wrecksDestroyed;
        if (objective->healthIndicator && objective->destroyedIndicator && objective->countsLives)
        {
            net->countsLives = 1;
            net->hasLivesBadge = 0;
            net->startLives = objective->startLives;
            net->livesLeft = objective->startLives;
        }
    }
}

// 0x823DD360
void Unreferenced_823DD360(Objective* base)
{
    auto* const objective = static_cast<Objective28*>(base);
    if (objective->avatar)
        Common_util_82384340(objective->avatar, 0);
    for (Entity** it = InlineArray_Begin<Entity*>(objective->objects); it < InlineArray_End<Entity*>(objective->objects);
         ++it)
    {
        MultiplayerObject* const net = (*it)->netObject;
        if (!g_isOnline || !net)
            continue;
        net->countsLives = 0;
        net->startLives = 0;
        net->livesLeft = 0;
        net->hasLivesBadge = 0;
        auto* const linked = reinterpret_cast<Entity*>(net->linkedObject);
        if (linked && linked->world)
        {
            auto* const linkedWorld = reinterpret_cast<GameWorld*>(linked->world);
            Common_util_825564F8(linkedWorld->level->display->healthBadges, net->linkedObject);
        }
    }
}

// The player's name in their colour's font tag.
std::u16string ColouredName(const Profile* player)
{
    uint32_t colour = 0;
    while (colour < 8 && g_playerColours[colour] != player->playerColour)
        ++colour;
    if (colour == 8)
        colour = 0;
    const std::string text = "<font color=[" + g_playerColourNames[colour] + "]>" + player->userName + "</font>";
    return std::u16string(text.begin(), text.end());
}

// 0x823DD410
void UsesStr_banjobrawl_suicide(Objective* base, const WorldMessage* message)
{
    auto* const objective = static_cast<Objective28*>(base);
    if (message->type == kObjMsgSceneAvatarRemoved)
    {
        const void* const object = static_cast<const WorldMessageObject*>(message)->object;
        auto* end = InlineArray_End<Entity*>(objective->objects);
        for (Entity** it = InlineArray_Begin<Entity*>(objective->objects); it < end; ++it)
        {
            if (*it != object)
                continue;
            InlineArray_Remove(&objective->objects, it);
            --it;
            --end;
        }
        if (object == objective->avatar)
            objective->avatar = nullptr;
        return;
    }
    if (message->type != kObjMsgBanjoChallengeMultiPlayerAwardKill)
        return;
    const auto* const kill = static_cast<const WorldMessageAwardKill*>(message);
    const uint32_t value = Session_LookupPlayerValue(kill->killer);
    WorldLevel* const level = base->level;
    std::u16string name;
    bool suicide = false;
    bool friendly = false;
    if (kill->victim)
    {
        name = ColouredName(kill->victim);
        suicide = kill->killer == kill->victim;
        friendly = Multiplayer_IsTeamGame() && kill->victim->team == kill->killer->team;
    }
    const auto cue = [&](int32_t id) {
        if (level->world)
            WorldHook4_util_823E7E90(level, level->world, id);
    };
    uint32_t dialog = 0;
    if (suicide)
    {
        cue(12);
        --objective->playerLives[value].count;
        dialog = LivePartyParams_Get("banjobrawl_suicide");
        name.clear();
    }
    else if (friendly)
    {
        cue(12);
        --objective->playerLives[value].count;
        dialog = LivePartyParams_Get("banjobrawl_destroyedotherfriendlyfire");
    }
    else if (kill->victim)
    {
        cue(11);
        ++objective->playerLives[value].count;
        dialog = LivePartyParams_Get("banjobrawl_destroyedother");
    }
    if (dialog)
        Common_util_823F0890(base->world->level->dialogQueue, &dialog, 0, kill->killer, "", 1, nullptr, 0,
                             name.empty() ? nullptr : name.c_str(), 0, 0, 0, 0);
}

// 0x823DD7D8
int32_t Unreferenced_823DD7D8(Objective* base, Profile* player)
{
    return static_cast<Objective28*>(base)->playerLives[Session_LookupPlayerValue(player)].count;
}

// 0x823DD818
void Unreferenced_823DD818(Objective* base, Profile* player, int32_t* out)
{
    out[Team(base, player)] = static_cast<Objective28*>(base)->playerLives[Session_LookupPlayerValue(player)].count;
}

// 0x823E0218, kinds 28's and 34's +0x08: frees the array at 0xA0.
template <typename T>
void InlineArray_Free_thunk_823E0218(Objective* base)
{
    InlineArray_Free(&static_cast<T*>(base)->objects);
}

// Kind 34: for holdTime thousandths after the start, holds the local map objects where they stood.
// 0x823E00D8
void InlineArray_Init_thunk_823E00D8(Objective* base)
{
    InlineArray_Init(&static_cast<Objective34*>(base)->objects, sizeof(Objective34Entry), 8, 0); // 48 bytes on the Xbox
}

// Sets the fields an entity is held at its position and rotation with.
void HoldEntity(Entity* entity, const Vec4& position, const Vec4& rotation)
{
    entity->hasNewTarget = 1;
    entity->stopsActuator = 1;
    entity->holdsTarget = 0;
    entity->movesToTarget = 1;
    entity->turnsToTarget = 1;
    entity->targetLinearDamping = 1.0f;
    entity->unk5E4 = 0.0f;
    entity->targetLinearPeriod = 0.2f;
    entity->targetAngularDamping = 1.0f;
    entity->targetTorqueSmoothing = 0.0f;
    entity->targetAngularPeriod = 0.2f;
    entity->targetPosition = position;
    entity->targetRotation = rotation;
}

// 0x823E00F0. The clock's low words are compared, unsigned.
int32_t Unreferenced_823E00F0(Objective* base, int32_t, GameWorld*, Entity*, Profile* player, float)
{
    auto* const objective = static_cast<Objective34*>(base);
    const uint64_t now = WorldHook4_util_823D5610(Common_util_823D5520());
    if (static_cast<uint32_t>(now - objective->startTime) > static_cast<uint32_t>(objective->holdTime))
        return 1;
    if (player != g_session.players[0])
        return 0;
    for (auto* entry = InlineArray_Begin<Objective34Entry>(objective->objects);
         entry < InlineArray_End<Objective34Entry>(objective->objects); ++entry)
    {
        if (IsLocal(entry->entity))
            HoldEntity(entry->entity, entry->position, entry->rotation);
    }
    return 0;
}

// 0x823E0220
void UsesStr_dialog_ingame_playerscoredgoal_d_d(Objective* base)
{
    auto* const objective = static_cast<Objective34*>(base);
    objective->startTime = WorldHook4_util_823D5610(Common_util_823D5520());
    WorldLevel* const level = base->level;
    if (!objective->skipsDialogs)
    {
        for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
        {
            Profile* const player = g_session.players[i];
            if (!level->playersInRound[Session_LookupPlayerValue(player)])
                continue;
            uint32_t fields[15] = {};
            TeamScorerField_util(&LevelGameFields(objective->gameLevel->netGame)->teamScorer, fields);
            Profile* const scorer = Session_FindPlayerByValue(static_cast<int32_t>(fields[2]));
            const int32_t team = objective->gameLevel->players[Session_LookupPlayerValue(scorer)].side;
            const std::u16string side = fields[3] ? g_gruntysGangName : g_banjosBearsName;
            const std::u16string name(scorer->userName.begin(),
                                      scorer->userName.begin() + std::min<size_t>(scorer->userName.size(), 63));
            char key[64];
            String_Printf(key, sizeof(key), "dialog_ingame_playerscoredgoal%d%d", team, fields[3]);
            AssetId dialog = 0;
            NamedAssets_Find(key, &dialog);
            char16_t text[128];
            WString_Printf(text, 128, u"%s|%s", name.c_str(), side.c_str());
            Common_util_823F0890(g_uiWorld->level->dialogQueue, &dialog, 0, player, "", 1, nullptr, 0, text, 0, 0,
                                 0, 0);
        }
    }
    if (!objective->freezesWorld)
        return;
    Common_util_82383B88(&base->world->holds, 0xFFFF, 0);
    for (auto& [key, object] : g_slaveParty->netObjects->objectsByClass.at(9))
    {
        auto* const entity = reinterpret_cast<Entity*>(object->linkedObject);
        if (!entity)
            continue;
        auto* const entry = static_cast<Objective34Entry*>(InlineArray_Push(&objective->objects));
        entry->entity = entity;
        entry->position = entity->position;
        entry->rotation = entity->rotation;
    }
}

// 0x823E0528
void Unreferenced_823E0528(Objective* base)
{
    auto* const objective = static_cast<Objective34*>(base);
    if (!objective->freezesWorld)
        return;
    Common_util_82383B88(&base->world->holds, 0xFFFF, 1);
    for (auto* entry = InlineArray_Begin<Objective34Entry>(objective->objects);
         entry < InlineArray_End<Objective34Entry>(objective->objects); ++entry)
    {
        Entity* const entity = entry->entity;
        entity->hasNewTarget = 0;
        entity->stopsActuator = 1;
        entity->holdsTarget = 0;
        if (!IsLocal(entity))
            entity->followsNet = 1;
    }
}

// 0x823E05D0
void Unreferenced_823E05D0(Objective* base, const WorldMessage* message)
{
    auto* const objective = static_cast<Objective34*>(base);
    if (message->type != kObjMsgSceneAvatarRemoved)
        return;
    const void* const object = static_cast<const WorldMessageObject*>(message)->object;
    for (auto* entry = InlineArray_Begin<Objective34Entry>(objective->objects);
         entry < InlineArray_End<Objective34Entry>(objective->objects); ++entry)
    {
        if (entry->entity == object)
        {
            InlineArray_Remove(&objective->objects, entry);
            return;
        }
    }
}

// Kind 24: a region moves along a path of points; the players score while their vehicles are in it.
// 0x823E2FB0. How many net players but the value's have their 0x490 flag set.
uint32_t UsesStr_fxEffectMPVehicleGainingPoints_helper_823E2FB0(uint32_t value)
{
    uint32_t count = 0;
    MultiplayerObjectCursor cursor;
    for (Common_util_823D7F58(&cursor); !Common_util_82267030(&cursor); ++cursor.current)
    {
        MultiplayerObject* const object = cursor.current->second;
        if (static_cast<uint32_t>(object->playerValue) != value &&
            static_cast<uint8_t>(SlavePlayerFields(object)->isInQotkRegion.vf14()))
            ++count;
    }
    return count;
}

// 0x823E2CE0. Offline: moves the region toward the next point at the leg's speed, unless group 1 holds the world.
void UsesStr_fxEffectMPVehicleGainingPoints_helper(Objective24* objective, float dt)
{
    const GameWorld* const world = objective->world;
    const bool held = world && (world->holds.holdCounts[1] || world->holds.releaseTimers[1] > 0.0f);
    InlineArray& path = objective->path;
    if (path.end == path.data || held)
        return;
    const auto* const points = InlineArray_Begin<Objective24Point>(path);
    const Objective24Point* const from = &points[objective->lastPoint];
    const bool moving = objective->lastPoint < static_cast<uint32_t>(path.count) - 1 || objective->isPathLooped;
    const Objective24Point* const to = moving ? &points[from->nextPoint] : from;
    LevelShape* const region = objective->region;
    const Vec4 leg{to->position.x - from->position.x, to->position.y - from->position.y, to->position.z - from->position.z, 0.0f};
    const Vec4 rest{to->position.x - region->center.x, to->position.y - region->center.y, to->position.z - region->center.z,
                    0.0f};
    const float legLength = std::sqrt(leg.x * leg.x + leg.y * leg.y + leg.z * leg.z);
    const float restLength = std::sqrt(rest.x * rest.x + rest.y * rest.y + rest.z * rest.z);
    const float step = legLength * dt / static_cast<float>(static_cast<uint32_t>(from->secondsToNext));
    Vec4 at;
    if (step < restLength)
    {
        const float scale = legLength != 0.0f ? step / legLength : 0.0f;
        at = Vec4{region->center.x + leg.x * scale, region->center.y + leg.y * scale, region->center.z + leg.z * scale,
                  region->center.w};
    }
    else
    {
        at = to->position;
        if (moving)
        {
            objective->lastPoint = from->nextPoint;
            entityStateDriveVehicle_util_8252FDE0(objective->avatar, true);
            entityStateDriveVehicle_util_8252FDE0(objective->avatar, false);
        }
    }
    if (objective->avatarRaise > 0.0f)
        at.y -= objective->avatarRaise; // kVecUnitY scaled
    region->center = at;
    if (Entity* const avatar = objective->avatar)
    {
        PlaceEntity(avatar, at);
        Common_util_82217AC8(avatar);
    }
}

// 0x823E14B0
int32_t UsesStr_fxEffectMPVehicleGainingPoints(Objective* base, int32_t, GameWorld* world, Entity* entity,
                                               Profile* player, float dt)
{
    auto* const objective = static_cast<Objective24*>(base);
    const uint32_t value = Session_LookupPlayerValue(player);
    if (!Player_SlotFromController(player))
    {
        if (g_isOnline)
            FnTable82100A40_util_823E2968(objective, true);
        else
            UsesStr_fxEffectMPVehicleGainingPoints_helper(objective, dt);
    }
    LevelShape* const region = objective->region;
    Entity* const vehicle = entity->ride;
    const Entity_C40* const seat = entity->seat;
    Vec4 point = entity->position;
    Vec4 at = Vec4{kVecZero.x, kVecZero.y, kVecZero.z, kVecZero.w};
    Objective24Player& mine = objective->players[value];
    const bool inside = LevelShape_ContainsPoint(&point, region) != 0;
    if (inside != static_cast<bool>(mine.isInRegion))
    {
        if (region->type <= 2)
            point = region->center;
        HudIndicatorEntry* const indicator = Vehicle_util_821DB010(
            objective->indicators, player, reinterpret_cast<Object*>(objective->avatar), &point);
        if (indicator)
            indicator->isHidden = inside ? 1 : 0;
    }
    mine.isInRegion = inside;
    bool scoring = false;
    if (vehicle && seat)
    {
        at = vehicle->position;
        scoring = LevelShape_ContainsPoint(&at, region) != 0;
        if (g_isOnline && vehicle->healthShare == 0.0f)
            scoring = false;
    }
    const uint64_t now = WorldHook4_util_823D5610(Common_util_823D5520());
    if (scoring)
    {
        ChallengeCue& sound = objective->level->challengeCues[13];
        if (!AudioEmitter_IsHandlePlaying(sound.soundHandle))
        {
            void* const handle = Audio_PlayCueHash(&sound.cueHash, world->audioWorkspace, 1.0f);
            Common_util_822617F0(nullptr, &sound.cueHash, nullptr, nullptr, world->audioWorkspace, false, nullptr, 1.0f);
            sound.soundHandle = handle;
        }
    }
    if (!scoring)
    {
        mine.lastScoreTime = 0;
        if (mine.effect)
        {
            Common_util_821ED860(world->effectManager, mine.effect);
            mine.effect = nullptr;
        }
    }
    else
    {
        if (!mine.isRideInRegion)
        {
            mine.lastScoreTime = now;
            if (objective->showsEffect)
            {
                AssetId effect = 0;
                NamedAssets_Find("fxEffectMPVehicleGainingPoints", &effect);
                mine.effect = World_SpawnEffect(world, &effect, &at, -1.0f, nullptr, 0, 0, 0);
            }
            if (mine.effect)
                mine.effect->instance->vf1(15, reinterpret_cast<uintptr_t>(&mine.effectSize));
        }
        if (!g_isOnline)
        {
            PlayerCamera* const block = entity->camera;
            if (block && objective->avatar)
            {
                Vec4 min;
                Vec4 max;
                avatar_GetWorldAabb(objective->avatar, &min, &max);
                if (block->hasFramedBox)
                {
                    block->framedLow = Vec4{std::min(block->framedLow.x, min.x), std::min(block->framedLow.y, min.y),
                                         std::min(block->framedLow.z, min.z), std::min(block->framedLow.w, min.w)};
                    block->framedHigh = Vec4{std::max(block->framedHigh.x, max.x), std::max(block->framedHigh.y, max.y),
                                         std::max(block->framedHigh.z, max.z), std::max(block->framedHigh.w, max.w)};
                }
                else
                {
                    block->framedLow = min;
                    block->framedHigh = max;
                }
                block->hasFramedBox = 1;
            }
        }
        if (mine.effect)
        {
            Effect* const effect = mine.effect->instance->ownerEffect;
            const Vec4 ahead{at.x + vehicle->velocity.x * 0.2f, at.y + vehicle->velocity.y * 0.2f,
                             at.z + vehicle->velocity.z * 0.2f, at.w + vehicle->velocity.w * 0.2f};
            effect->position = ahead;
            effect->placedPosition = ahead;
            effect->axis = Vec4{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
            effect->placedAxis = effect->axis;
        }
        if (g_isOnline)
        {
            if (now - mine.lastScoreTime >= static_cast<uint32_t>(1000 * objective->tickSeconds))
            {
                mine.score += Multiplayer_IsTeamGame()
                                  ? 1
                                  : objective->tickScores[UsesStr_fxEffectMPVehicleGainingPoints_helper_823E2FB0(value)];
                mine.lastScoreTime = now;
            }
        }
        else
        {
            mine.secondsInRegion += dt;
            mine.score = static_cast<uint32_t>(static_cast<int64_t>(mine.secondsInRegion));
        }
    }
    mine.isRideInRegion = scoring;
    if (g_isOnline)
    {
        if (MultiplayerObject* const net = NetPlayer_FindBySlot(static_cast<int32_t>(value)))
            NetField_SetBool(&SlavePlayerFields(net)->isInQotkRegion, mine.isRideInRegion != 0);
    }
    if (mine.score < objective->targetScore)
        return 0;
    mine.score = objective->targetScore;
    return 1;
}

// 0x823E19C0. Puts the region and avatar at the current point, lets the avatar go, adds the local players'
// indicators and starts the clock. The Xbox leaves the indicator's position unset for shapes of type 3 and up, and
// doesn't check the avatar.
void Unreferenced_823E19C0(Objective* base)
{
    auto* const objective = static_cast<Objective24*>(base);
    InlineArray& path = objective->path;
    if (path.end != path.data && objective->region)
    {
        const Objective24Point& point = InlineArray_Begin<Objective24Point>(path)[objective->lastPoint];
        objective->region->center = point.position;
        if (Entity* const avatar = objective->avatar)
        {
            PlaceEntity(avatar, point.position);
            Common_util_82217AC8(avatar);
        }
    }
    if (Entity* const avatar = objective->avatar)
    {
        --avatar->hiddenCount;
        Common_util_82529A80(avatar);
    }
    if (objective->regionIndicator && objective->indicators)
    {
        Vec4 position{0.0f, 0.0f, 0.0f, 0.0f};
        if (objective->region->type <= 2)
            position = objective->region->center;
        for (uint32_t slot = 0; slot < 2; ++slot)
        {
            if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
                HudIndicators_Add(objective->world, objective->indicators, player,
                                  reinterpret_cast<Object*>(objective->avatar), &position, objective->regionIndicator, 1, 0,
                                  nullptr, false);
        }
    }
    objective->pointLeftTime = WorldHook4_util_823D5610(Common_util_823D5520());
}

// 0x823E30A8
void Unreferenced_helper_823E30A8(Objective24* objective)
{
    if (!objective->isPathFreed)
    {
        InlineArray_Free(&objective->path);
        objective->isPathFreed = 1;
    }
    for (Objective24Player& player : objective->players)
    {
        if (player.effect)
        {
            Common_util_821ED860(objective->world->effectManager, player.effect);
            player.effect = nullptr;
        }
    }
    if (objective->avatar)
    {
        Common_util_82384340(objective->avatar, 0);
        objective->avatar = nullptr;
    }
    if (!objective->hasDigitModels)
        return;
    for (ModelInstance*& model : objective->digitModels)
    {
        if (model)
        {
            DelayedRelease_Free(model);
            model = nullptr;
        }
    }
    objective->hasDigitModels = 0;
}

// 0x823E1B60, kind 24's +0x08 and +0x1C.
void Unreferenced_823E1B60(Objective* base)
{
    Unreferenced_helper_823E30A8(static_cast<Objective24*>(base));
}

// 0x823E1B68
void Unreferenced_823E1B68(Objective* base, const WorldMessage* message)
{
    auto* const objective = static_cast<Objective24*>(base);
    if (message->type == kObjMsgSceneAvatarRemoved &&
        static_cast<const WorldMessageObject*>(message)->object == objective->avatar)
        objective->avatar = nullptr;
}

// 0x823E1B90
int32_t Unreferenced_823E1B90(Objective* base, Profile* player)
{
    return static_cast<int32_t>(static_cast<Objective24*>(base)->players[Session_LookupPlayerValue(player)].score);
}

// 0x823E1BD0
void Unreferenced_823E1BD0(Objective* base, Profile* player, int32_t* out)
{
    const auto* const objective = static_cast<Objective24*>(base);
    const uint32_t score = objective->players[Session_LookupPlayerValue(player)].score;
    out[objective->level->players[Session_LookupPlayerValue(player)].side] = static_cast<int32_t>(score);
}

// The angles of a quaternion as Common_util_822B9CE8 takes them: x, then y (0 near a quarter turn of x), then z.
void QuaternionAngles(const Vec4& q, float* out)
{
    const float sinX = q.z * 2.0f * q.y - q.w * (q.x * 2.0f);
    const float sinY = q.w * (q.y * 2.0f) + q.z * 2.0f * q.x;
    const float cosY = 1.0f - (q.y * (q.y * 2.0f) + q.x * (q.x * 2.0f));
    const float cosX = std::sqrt(cosY * cosY + sinY * sinY);
    if (cosX <= 0.000001f)
    {
        out[2] = Math_Atan2(-(q.y * 2.0f * q.x - q.w * (q.z * 2.0f)), 1.0f - (q.z * (q.z * 2.0f) + q.y * (q.y * 2.0f)));
        out[0] = Math_Atan2(-sinX, cosX);
        out[1] = 0.0f;
    }
    else
    {
        out[2] = Math_Atan2(q.y * 2.0f * q.x + q.w * (q.z * 2.0f), 1.0f - (q.z * (q.z * 2.0f) + q.x * (q.x * 2.0f)));
        out[0] = Math_Atan2(-sinX, cosX);
        out[1] = Math_Atan2(sinY, cosY);
    }
}

// 0x823E1C28, kind 24's +0x14: draws the score left to win above the region, facing the camera, up to 3 digits.
void Unreferenced_823E1C28(Objective* base, uint32_t, uint32_t slot)
{
    auto* const objective = static_cast<Objective24*>(base);
    if (!objective->hasDigitModels)
        return;
    const uint32_t value = Session_LookupPlayerValue(Session_GetLocalPlayerInSlot(slot, false));
    RenderFrameMessage message = {};
    message.drawContext = g_drawContexts[2];
    message.drawMode = 4;
    message.boneSlot = objective->world->frameIndex;
    message.viewport = slot;
    message.color = Vec4{kVecOne.x, kVecOne.y, kVecOne.z, kVecOne.w};
    const int32_t left = std::max(static_cast<int32_t>(objective->targetScore - objective->players[value].score), 0);
    Common_util_82373EB8(nullptr, g_drawContexts[2], 4);
    const float start = left >= 100 ? objective->digitSpacing : left >= 10 ? objective->digitSpacing * 0.5f : 0.0f;
    int32_t power = 1;
    for (int32_t digit = 0; digit < 3; ++digit, power *= 10)
    {
        if (left < power && digit)
            break;
        const Vec4 offset{-(objective->digitSpacing * static_cast<float>(digit) - start), objective->digitHeight, 0.0f, 0.0f};
        const int32_t shown = left % (power * 10) / power % 10;
        float angles[3];
        QuaternionAngles(g_currentCamera->rotation, angles);
        const Vec4 turned = Vector3_RotateByEuler(angles, offset);
        const Vec4& centre = objective->region->center;
        const float scale = objective->digitScale;
        Matrix44 m = Matrix44_RotationQuaternion(Quat_Normalize(Quat_FromEuler(angles)));
        for (int32_t row = 0; row < 3; ++row)
            m.r[row] = Vec4{m.r[row].x * scale, m.r[row].y * scale, m.r[row].z * scale, m.r[row].w * scale};
        m.r[3] = Vec4{centre.x + turned.x, centre.y + turned.y, centre.z + turned.z, 1.0f};
        Common_util_822E4EE0(objective->digitModels[shown], &message, &m, 1, 0, -1);
    }
}

// Kind 21: behind a transition, sets the level's game up again for its groups, then shows a dialog and a countdown.
// 0x823E39F0. The countdown's callback, with the objective as its context.
void Unreferenced_callback(GameWorld* context, Profile*)
{
    auto* const objective = reinterpret_cast<Objective21*>(context);
    if (objective->holdsWorldGroups)
    {
        Common_util_82383B88(&objective->world->holds, 0xFFFF, 1);
        objective->holdsWorldGroups = 0;
    }
    if (GameWorld* const world = objective->world)
        WorldHook4_util_823E7E90(objective->level, world, 25);
    objective->isCountdownDone = 1;
}

// 0x823E34A8. Only player value 0 runs it; it's done once the countdown has called back.
int32_t Unreferenced_823E34A8(Objective* base, int32_t, GameWorld* world, Entity*, Profile* player, float)
{
    auto* const objective = static_cast<Objective21*>(base);
    if (Session_LookupPlayerValue(player))
        return 0;
    WorldLevel* const level = objective->level;
    if (objective->holdsTransition && Game_IsLoading())
    {
        if (objective->wasGameSetUp)
        {
            WorldHook4_util_824FC908(level, 0);
            if (g_transitionHolds-- == 1)
                Transitions_RestoreAfterHold();
            if (objective->dialog)
            {
                objective->dialogId = Common_util_823F0890(objective->world->level->dialogQueue, &objective->dialog, 0,
                                                        g_session.players[0], "", 1, nullptr, 0, 0, 0, 0, 0, 0);
                objective->wasDialogQueued = 1;
            }
            else
            {
                WorldHook4_util_82553630(player, Unreferenced_callback, objective);
            }
            objective->holdsTransition = 0;
        }
        else
        {
            if (objective->resetsGroups)
                Unreferenced_helper_824FCBB8(level, false, false); // inlined on the Xbox
            level->gameRef = objective->elementGroups;
            Common_util_825424C8(world, nullptr, 0);
            WorldHook4_util_824FCA88(level);
            WorldHook4_util_824FCFD0(level, true);
            objective->wasGameSetUp = 1;
        }
    }
    if (objective->wasDialogQueued && !objective->wasCountdownShown && objective->dialogId == -1)
    {
        objective->wasCountdownShown = 1;
        WorldHook4_util_82553630(player, Unreferenced_callback, objective);
    }
    if (!objective->isCountdownDone)
        return 0;
    WorldHook4_util_825026D8(level);
    return 1;
}

// 0x823E3858. Once set up, resets its groups again, the level's own groups put back after.
void Unreferenced_823E3858(Objective* base)
{
    auto* const objective = static_cast<Objective21*>(base);
    WorldLevel* const level = objective->level;
    if (!level || !objective->wasGameSetUp)
        return;
    const int32_t groups = level->gameRef;
    level->gameRef = objective->elementGroups;
    Unreferenced_helper_824FCBB8(level, true, false);
    level->gameRef = groups;
}

// 0x823E38C8. Begins its transition and lowers the world's groups, once each.
void Unreferenced_823E38C8(Objective* base)
{
    auto* const objective = static_cast<Objective21*>(base);
    if (!objective->holdsTransition)
    {
        Transitions_Begin(0, 0);
        objective->holdsTransition = 1;
    }
    if (!objective->holdsWorldGroups)
    {
        Common_util_82383B88(&objective->world->holds, 0xFFFF, 0);
        objective->holdsWorldGroups = 1;
    }
    WorldLevel* const level = objective->level;
    objective->wasDialogQueued = 0;
    if (level->hasRounds)
        ++level->shownRound;
}

// 0x823E3968
void Unreferenced_823E3968(Objective* base, const WorldMessage* message)
{
    auto* const objective = static_cast<Objective21*>(base);
    if (message->type == kObjMsgBanjoDialogEnded &&
        static_cast<const WorldMessageDialogEnded*>(message)->dialog->id == objective->dialogId)
        objective->dialogId = -1;
}

// 0x823E3998. Scores nothing for the player's team, through the level.
void Unreferenced_823E3998(Objective* base, Profile* player, int32_t* out)
{
    out[base->level->players[Session_LookupPlayerValue(player)].side] = 0;
}

// Kind 2: done once a block's vehicle in the region has the blueprint's shape.
// Runs the two calls on the shape vehicle once.
void TakeShape(Objective2* objective)
{
    if (!objective->targetVehicle || objective->isTargetPrepared)
        return;
    Common_util_823A5D68(objective->targetVehicle, true);
    Common_util_823A5D18(objective->targetVehicle);
    objective->isTargetPrepared = 1;
}

// 0x823D8FB8. The objective cue plays in the world on success.
int32_t Unreferenced_823D8FB8(Objective* base, int32_t, GameWorld* world, Entity*, Profile*, float)
{
    auto* const objective = static_cast<Objective2*>(base);
    const Array* const blocks = objective->blocks;
    const bool any = blocks && blocks->end != blocks->begin;
    TakeShape(objective);
    if (!any)
        return 0;
    for (auto** it = Begin<VehicleBlock>(blocks); it < End<VehicleBlock>(blocks); ++it)
    {
        Entity* const vehicle = (*it)->vehicle;
        if (!vehicle || !objective->region)
            continue;
        const Vec4 position = vehicle->position;
        if (LevelShapes_FindByIdContainingPoint(&objective->world->levelShapes, &position, objective->region, false) &&
            EntityAvatarCPUGamePlayCreatorLocator_util(vehicle, objective->targetVehicle))
        {
            if (world)
                WorldHook4_util_823E7E90(objective->world->level, world, kCueObjectiveDone);
            return 1;
        }
    }
    return 0;
}

// 0x823D91C8, also the first part of 0x823D90D8.
void Unreferenced_823D91C8(Objective* base)
{
    ReleaseTexture(static_cast<Objective2*>(base)->regionTexture);
}

// 0x823D90D8
void Unreferenced_823D90D8(Objective* base)
{
    auto* const objective = static_cast<Objective2*>(base);
    ReleaseTexture(objective->regionTexture);
    if (objective->blocks)
    {
        Mem_Free(objective->blocks);
        objective->blocks = nullptr;
    }
}

// 0x823D91E8
int32_t Unreferenced_823D91E8(Objective* base, Profile* player)
{
    const auto* const objective = static_cast<const Objective2*>(base);
    return objective->counts[Session_LookupPlayerValue(player)] * objective->points;
}

// 0x823D9230
void Unreferenced_823D9230(Objective* base, Profile* player, int32_t* out)
{
    const auto* const objective = static_cast<const Objective2*>(base);
    const int32_t score = objective->counts[Session_LookupPlayerValue(player)] * objective->points;
    out[Team(base, player)] = score;
}

// 0x823D9138. Marks each block for the local players with indicator blockIndicator. The Xbox reads the list even when
// the setup found no blocks to make one.
void Unreferenced_823D9138(Objective* base)
{
    auto* const objective = static_cast<Objective2*>(base);
    if (!objective->blocks)
        return;
    for (auto** it = Begin<VehicleBlock>(objective->blocks); it < End<VehicleBlock>(objective->blocks);
         ++it)
    {
        ForLocalPlayers([&](Profile* player) {
            if (objective->indicators)
                HudIndicators_Add(objective->world, objective->indicators, player, reinterpret_cast<Object*>(*it),
                                  nullptr, objective->blockIndicator, 1, 0, nullptr, false);
        });
    }
}

// Kind 7: done once every object of the player's side is up at the height.
// 0x823E7900. Keeps the first side's highest; the objective cue plays in the world when done.
int32_t Unreferenced_823E7900(Objective* base, int32_t, GameWorld* world, Entity* entity, Profile*, float)
{
    auto* const objective = static_cast<Objective7*>(base);
    InlineArray& entries = Common_util_82206CB0(entity) ? objective->firstObjects : objective->secondObjects;
    float best = 0.0f;
    bool done = true;
    for (auto* it = InlineArray_Begin<Objective7Entry>(entries); it < InlineArray_End<Objective7Entry>(entries); ++it)
    {
        const float height = Height(it->object);
        if (Common_util_82206CB0(entity) && height > best)
            best = height;
        if (height < objective->targetHeight)
            done = false;
    }
    objective->highest = best;
    if (!done)
        return 0;
    if (world)
        WorldHook4_util_823E7E90(objective->level, world, kCueObjectiveDone);
    return 1;
}

// 0x823E7A00
void Unreferenced_823E7A00(Objective* base)
{
    auto* const objective = static_cast<Objective7*>(base);
    InlineArray_Free(&objective->firstObjects);
    InlineArray_Free(&objective->secondObjects);
}

// 0x823E7B78
int32_t Unreferenced_823E7B78(Objective* base, Profile*)
{
    return static_cast<int32_t>(static_cast<Objective7*>(base)->highest);
}

// 0x823E7B90
void Unreferenced_823E7B90(Objective* base, Profile* player, int32_t* out)
{
    out[Team(base, player)] = static_cast<int32_t>(static_cast<Objective7*>(base)->highest);
}

// 0x823E7A38. Marks the first side's objects for the local players.
void Unreferenced_823E7A38(Objective* base)
{
    auto* const objective = static_cast<Objective7*>(base);
    if (!objective->indicators || !objective->objectIndicator)
        return;
    ForLocalPlayers([&](Profile* player) {
        for (auto* it = InlineArray_Begin<Objective7Entry>(objective->firstObjects);
             it < InlineArray_End<Objective7Entry>(objective->firstObjects); ++it)
            HudIndicators_Add(objective->world, objective->indicators, player, reinterpret_cast<Object*>(it->object),
                              nullptr, objective->objectIndicator, 1, 0, nullptr, false);
    });
}

// 0x823E7AD8. Drops a removed avatar from both lists.
void Unreferenced_823E7AD8(Objective* base, const WorldMessage* message)
{
    auto* const objective = static_cast<Objective7*>(base);
    if (message->type != kObjMsgSceneAvatarRemoved)
        return;
    const void* const object = static_cast<const WorldMessageObject*>(message)->object;
    for (InlineArray* entries : {&objective->firstObjects, &objective->secondObjects})
    {
        auto* end = InlineArray_End<Objective7Entry>(*entries);
        for (auto* it = InlineArray_Begin<Objective7Entry>(*entries); it < end; ++it)
        {
            if (it->object == object)
            {
                InlineArray_Remove(entries, it);
                --it;
                --end;
            }
        }
    }
}

// Kind 3: each object scores once it's gone through the gate and settled in the region; done at targetScore points.
Vec4 Minus(const Vec4& a, const Vec4& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}
Vec4 Plus(const Vec4& a, const Vec4& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}
Vec4 Scaled(const Vec4& v, float scale)
{
    return {v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}
float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// Whether the value is from the lower of the two up to, but not at, the higher.
bool InSpan(float value, float a, float b)
{
    return a > b ? value >= b && value < a : value >= a && value < b;
}

// 0x823D4BB0. The gate's two ends: its position less and plus halfWidth along its turned x axis.
void Group823D4BB0(const ObjectivePoint* gate, Vec4* first, Vec4* second)
{
    const Vec4 position{gate->position[0], gate->position[1], gate->position[2], 0.0f};
    const Vec4 axis = Scaled(Common_util_82234CA8(gate->angles, Vec4{kVecUnitX.x, kVecUnitX.y, kVecUnitX.z, kVecUnitX.w}),
                             gate->halfWidth);
    *first = Minus(position, axis);
    *second = Plus(position, axis);
}

// 0x82368388. Where the line from a to b meets the plane (its normal in xyz, distance in w); false, with NaN in
// out, when they're parallel.
bool Group82368388(Vec4* out, const Vec4& plane, const Vec4& a, const Vec4& b)
{
    const float fromA = Dot3(plane, a);
    const float along = fromA - Dot3(plane, b);
    Vec4 point;
    if (std::fabs(along) <= std::numeric_limits<float>::epsilon())
    {
        const float nan = std::numeric_limits<float>::quiet_NaN();
        point = {nan, nan, nan, nan};
    }
    else
    {
        point = Plus(a, Scaled(Minus(b, a), (fromA + plane.w) / along));
    }
    if (out)
        *out = point;
    return !std::isnan(point.x) && !std::isnan(point.y) && !std::isnan(point.z) && !std::isnan(point.w);
}

// 0x823DEB80. Sets passedGate once the object's moved through the gate since the last update: type 1 gates are round,
// type 2 boxes. Then the local players' gate indicator goes; until then the position is kept.
void Unreferenced_helper_823DEB80(const Objective3* objective, const ObjectivePoint* gate, const Vec4* position,
                                  Objective3Entry* entry)
{
    const Vec4 centre{gate->position[0], gate->position[1], gate->position[2], 0.0f};
    Vec4 first;
    Vec4 second;
    Group823D4BB0(gate, &first, &second);
    const Vec4 normal =
        Vector3_RotateByEuler(gate->angles, Vec4{kVecNegUnitZ.x, kVecNegUnitZ.y, kVecNegUnitZ.z, kVecNegUnitZ.w});
    const Vec4 up = Vector3_RotateByEuler(gate->angles, Vec4{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w});
    const Vec4 height = Scaled(up, gate->halfExtent);
    const bool ahead = Dot3(Minus(*position, first), normal) > 0.0f;
    const bool wasAhead = Dot3(Minus(entry->lastPosition, first), normal) > 0.0f;
    if (entry->hasLastPosition && ahead != wasAhead)
    {
        const Vec4 plane{normal.x, normal.y, normal.z, -Dot3(centre, normal)};
        Vec4 hit;
        if (Group82368388(&hit, plane, entry->lastPosition, *position))
        {
            if (gate->shape == 1)
            {
                const Vec4 offset = Minus(hit, centre);
                if (std::sqrt(Dot3(offset, offset)) < gate->halfWidth)
                    entry->passedGate = 1;
            }
            else if (gate->shape == 2)
            {
                const Vec4 low = Minus(first, height);
                const Vec4 high = Plus(second, height);
                if (InSpan(hit.x, low.x, high.x) && InSpan(hit.y, low.y, high.y) && InSpan(hit.z, low.z, high.z))
                    entry->passedGate = 1;
            }
        }
    }
    if (!entry->passedGate)
    {
        entry->hasLastPosition = 1;
        entry->lastPosition = *position;
    }
    else if (objective->gateIndicator)
    {
        ForLocalPlayers([&](Profile* player) {
            HudIndicators_Remove(objective->indicators, player, nullptr, &centre);
        });
    }
}

// 0x823DEE90. Online, sends each other rider of the entity's ride who has a net object and a player the finish
// round message, while the entity's seat has its firstPoint and isDriverSeat set.
void Unreferenced_helper_823DEE90(const Objective3* objective, Entity* entity)
{
    if (!g_isOnline)
        return;
    const Entity_C40* const seat = entity->seat;
    Entity* const ride = entity->ride;
    if (!ride || !seat || !seat->firstPoint || !seat->isDriverSeat)
        return;
    for (Entity* rider = Vehicle_util_825F66B0(ride, nullptr, 1); rider;
         rider = Vehicle_util_825F66B0(ride, rider, 1))
    {
        MultiplayerObject* const net = rider->netObject;
        if (rider == entity || !net || !rider->player)
            continue;
        const WorldLevel* const level = objective->world->level;
        const auto value = static_cast<int32_t>(Session_LookupPlayerValue(rider->player));
        BanjoactorFinishChallengeRoundMessage* const message = BanjoactorFinishChallengeRoundMessage_Create();
        if (message)
        {
            message->playerValue = value;
            message->round = level->roundIndex;
        }
        Common_util_823DF0A0(message, -1);
        MultiplayerSession* const party = g_slaveParty;
        NetMachine* const peer = Common_util_8268C3F0(party, net->fields->owner->key);
        Common_util_8269B890(party, message, Common_util_8268C608(peer));
    }
}

} // namespace

// 0x824B2DC8. All but the time and the closing set bit go 100 up; the time is in ms, at most 0xFFFFFF.
void FnTable82122488_util_helper(MultiplayerObject* player, int32_t score, const int32_t* pair, float time)
{
    static constexpr int32_t kWidths[5] = {16, 16, 16, 24, 1};
    uint32_t ms = static_cast<uint32_t>(static_cast<int64_t>(time * 1000.0f));
    if (ms > 0xFFFFFF)
        ms = 0xFFFFFF;
    const uint32_t values[5] = {static_cast<uint32_t>(score + 100), static_cast<uint32_t>(pair[0] + 100),
                                static_cast<uint32_t>(pair[1] + 100), ms, 1};
    uint8_t bytes[10] = {};
    BitStream stream{0, 0, bytes, 10, bytes, 10};
    for (int i = 0; i < 5; ++i)
        BitStream_WriteBits(&stream, values[i], kWidths[i]);
    NetField_SetBytes10(&SlavePlayerFields(player)->playerState, bytes);
}

// 0x82504DB8. Marks the rider scored; after the last group its score goes out, else the next round number does.
void FnTable82122488_util(WorldLevel* level, uint32_t value)
{
    const ObjectiveGroupLink* next = nullptr;
    for (uint32_t i = 0; i < level->groupLinkCount; ++i)
    {
        if (level->groupLinks[i].groupId == WorldHook4_util_825015F0(level, level->currentGroupId)->groupId)
        {
            next = &level->groupLinks[i];
            break;
        }
    }
    const bool last = !next || next->nextGroupOnPass == -1;
    MultiplayerObject* const player = NetPlayer_FindBySlot(static_cast<int32_t>(value));
    if (!player)
        return;
    NetField_SetBool(&SlavePlayerFields(player)->canGroupExpire, true);
    if (last)
    {
        FnTable82122488_util_helper(player, level->playerScores[value].score, level->players[value].sideScores,
                                    level->playerScores[value].time);
        level->players[value].finishScoreSent = 1;
    }
    else
    {
        NetField_SetByteInRange(&SlavePlayerFields(player)->readyGroup, static_cast<uint8_t>(level->roundIndex + 1));
    }
}

namespace
{
// Whether the level's current group has its hasTimeLimit set and its elapsedTime up to its timeLimit.
bool GroupTimeUp(const Objective3* objective)
{
    WorldLevel* const level = objective->level;
    if (!level->gameRecords)
        return false;
    const ObjectiveGroup* const group = WorldHook4_util_825015F0(level, level->currentGroupId);
    return group && group->hasTimeLimit && group->elapsedTime >= group->timeLimit;
}

// The player's net object's flag at 0x420, online.
void SetScoredFlag(uint32_t value, bool scored)
{
    if (!g_isOnline)
        return;
    if (MultiplayerObject* const net = NetPlayer_FindBySlot(static_cast<int32_t>(value)))
        NetField_SetBool(&SlavePlayerFields(net)->canGroupExpire, scored);
}

// Lowers the level's per player flags for the player and lets the entity go.
void LowerFlags(Objective3* objective, Profile* player, Objective3Player& mine)
{
    Unreferenced_shared_824FF0A8(objective->level, player, 0);
    if (objective->unk164)
        Unreferenced_shared_824FF118(objective->level, player, 0);
    mine.heldEntity = nullptr;
}

// 0x823DDCC0. Online only the objects the player controls count. Each out of the region scores by its speed, or
// scoreRegion's best, once its slowTime passes slowTimeLimit; the Xbox doesn't check the gate, which can be gone.
int32_t Unreferenced_823DDCC0(Objective* base, int32_t, GameWorld*, Entity* entity, Profile* player, float dt)
{
    auto* const objective = static_cast<Objective3*>(base);
    const uint32_t value = Session_LookupPlayerValue(player);
    Objective3Player& mine = objective->players[value];
    if (mine.waitTime != 0.0f)
    {
        mine.waitTime -= dt;
        if (!(mine.waitTime < 0.0f))
            return 0;
        if (mine.heldEntity)
        {
            if (objective->locksInput)
            {
                --entity->body->noInputCount;
                objective->isInputLocked = 0;
            }
            LowerFlags(objective, player, mine);
        }
        Unreferenced_helper_823DEE90(objective, entity);
        return mine.score < objective->targetScore ? 2 : 1;
    }

    int32_t counted = 0;
    if (Array* const entries = objective->objects)
    {
        bool waiting = false;
        Entity* scored = nullptr;
        auto* end = reinterpret_cast<Objective3Entry*>(entries->end);
        for (auto* it = reinterpret_cast<Objective3Entry*>(entries->begin); it < end; ++it)
        {
            if (g_isOnline)
            {
                WorldMessageControllerPlayer message{};
                WorldMessage_Init(&message, kObjMsgObjectGetControllerPlayerId);
                it->object->vf3(&message);
                if (!message.wasAnswered || message.player != player)
                    continue;
            }
            auto* const object = reinterpret_cast<Entity*>(it->object);
            ++counted;
            const Vec4 position = object->position;
            if (!it->passedGate && objective->gate)
                Unreferenced_helper_823DEB80(objective, objective->gate, &position, it);
            if (objective->region)
            {
                if (!LevelShapes_FindByIdContainingPoint(&objective->world->levelShapes, &position, objective->region,
                                                         false) ||
                    mine.hasLeftRegion)
                {
                    mine.hasLeftRegion = 1;
                    if (!it->passedGate)
                        return 2;
                    SetScoredFlag(value, false);
                    if (objective->needsRide && !entity->ride)
                        return 2;
                    const bool across = object->isProbeInWater || object->isPartlySubmerged;
                    const Vec4& velocity = object->velocity;
                    float speed;
                    if (!across && it->scoreTime >= 0.5f)
                    {
                        speed = std::sqrt(Dot3(velocity, velocity));
                        it->slowTime = speed < objective->fastSpeed ? it->slowTime + dt : std::max(it->slowTime - dt, 0.0f);
                    }
                    else
                    {
                        speed = std::sqrt(velocity.z * velocity.z + velocity.x * velocity.x);
                        if (speed >= objective->fastSpeedAcross)
                        {
                            it->slowTime = std::max(it->slowTime - dt * 0.5f, 0.0f);
                        }
                        else
                        {
                            it->slowTime += dt;
                            if (across)
                                it->scoreTime = 0.0f;
                        }
                    }
                    scored = object;
                    it->scoreTime += dt;
                    if (!objective->scoreRegion && dt != 0.0f)
                        mine.score += speed * dt;
                    if (it->slowTime > objective->slowTimeLimit)
                    {
                        if (objective->scoreRegion)
                        {
                            InlineArray& regions = objective->scoredRegions;
                            regions.end = regions.data;
                            regions.count = 0;
                            LevelShapes_CollectContainingPoint(&objective->world->levelShapes, &position, objective->scoreRegion,
                                                               &regions);
                            float best = 0.0f;
                            for (auto** region = InlineArray_Begin<LevelShape*>(regions);
                                 region < InlineArray_End<LevelShape*>(regions); ++region)
                                best = std::max(best, static_cast<float>((*region)->amount));
                            mine.score += best;
                        }
                        Array_RemoveElement(entries, it);
                        --it;
                        --end;
                        SetScoredFlag(value, true);
                    }
                    continue;
                }
                if (g_isOnline && !it->passedGate && GroupTimeUp(objective))
                {
                    Unreferenced_helper_823DEE90(objective, entity);
                    return 2;
                }
            }
            waiting = true;
        }
        if (!waiting && !mine.heldEntity)
        {
            if (objective->locksInput)
            {
                ++entity->body->noInputCount;
                objective->isInputLocked = 1;
            }
            Unreferenced_shared_824FF0A8(objective->level, player, 1);
            if (objective->unk164)
                Unreferenced_shared_824FF118(objective->level, player, 1);
            mine.heldEntity = entity;
        }
        if (objective->isInputLocked && entity && entity->camera)
        {
            PlayerCamera* const body = entity->camera;
            if (scored)
            {
                body->standInTarget = scored;
                body->requestedMode = 7;
                body->requestedDistance = 32;
            }
            else
            {
                body->viewJumped = 1;
                body->modeJumped = 1;
            }
        }
    }
    if (!objective->objects || counted)
        return 0;
    if (objective->scoreWait != 0.0f)
    {
        const auto score = static_cast<int32_t>(mine.score);
        if (UIScene* const scene = IngameView_GetScoreTimeAwardScene(g_app->layoutStack, player))
            Unreferenced_helper_825CBC28(static_cast<ScoreTimeAwardScene*>(scene), score);
        mine.waitTime = objective->scoreWait;
        return 0;
    }
    if (mine.heldEntity)
    {
        if (objective->locksInput)
        {
            --entity->body->noInputCount;
            objective->isInputLocked = 0;
            if (PlayerCamera* const body = entity->camera)
            {
                body->viewJumped = 1;
                body->modeJumped = 1;
            }
        }
        LowerFlags(objective, player, mine);
    }
    Unreferenced_helper_823DEE90(objective, entity);
    return mine.score < objective->targetScore ? 2 : 1;
}

// Lets the region texture go, clears the level's per player flags and lets the players' entities go. Only the
// Xbox's free checks the level.
void ReleaseKind3(Objective3* objective)
{
    ReleaseTexture(objective->regionTexture);
    if (WorldLevel* const level = objective->level)
    {
        std::fill(std::begin(level->playerEndlessResources), std::end(level->playerEndlessResources), uint8_t{0});
        level->endlessResources = 0;
        if (objective->unk164)
        {
            std::fill(std::begin(level->playerFlightBlocked), std::end(level->playerFlightBlocked), uint8_t{0});
            level->flightBlocked = 0;
        }
    }
    for (Objective3Player& player : objective->players)
    {
        if (!player.heldEntity)
            continue;
        if (objective->locksInput)
            --player.heldEntity->body->noInputCount;
        player.heldEntity = nullptr;
    }
}

void ReleaseHolograms(Objective3* objective)
{
    for (int32_t i = 0; i < objective->hologramCount; ++i)
    {
        if (objective->holograms[i])
        {
            objective->holograms[i]->isStopped = 1;
            objective->holograms[i] = nullptr;
        }
    }
    objective->hologramCount = 0;
}

void ReleaseTextures(Objective3* objective)
{
    for (auto** it = InlineArray_Begin<RegionWalls*>(objective->scoreRegionTextures);
         it < InlineArray_End<RegionWalls*>(objective->scoreRegionTextures); ++it)
        ReleaseTexture(*it);
    InlineArray_Free(&objective->scoreRegionTextures);
}

// 0x823DE330
void Unreferenced_823DE330(Objective* base)
{
    auto* const objective = static_cast<Objective3*>(base);
    ReleaseKind3(objective);
    InlineArray_Free(&objective->scoredRegions);
    ReleaseTextures(objective);
    if (objective->objects)
    {
        Mem_Free(objective->objects);
        objective->objects = nullptr;
    }
    if (objective->gate)
    {
        Mem_Free(objective->gate);
        objective->gate = nullptr;
    }
    ReleaseHolograms(objective);
}

// 0x823DE888
int32_t Unreferenced_helper_823DE888(Objective* base, Profile* player)
{
    return static_cast<int32_t>(static_cast<Objective3*>(base)->players[Session_LookupPlayerValue(player)].score);
}

// 0x823DE8D0
void Unreferenced_823DE8D0(Objective* base, Profile* player, int32_t* out)
{
    out[Team(base, player)] = Unreferenced_helper_823DE888(base, player);
}

// 0x82543518. A hologram of each region with the id that isn't flagged out and whose amount is 1 to 999, drawn in
// the world's digits; up to 32 go in out. The Xbox reuses the last position for a shape of type 3 or up.
int32_t Unreferenced_helper_82543518(GameWorld* world, int32_t id, HologramEffect** out)
{
    constexpr int32_t kMaxHolograms = 32;
    constexpr int32_t kMaxNumber = 1000;
    int32_t count = 0;
    Vec4 position{0.0f, 0.0f, 0.0f, 0.0f};
    for (LevelShape* shape = world->levelShapes.begin; shape < world->levelShapes.end && count < kMaxHolograms; ++shape)
    {
        if (shape->id != id || (shape->flags & kRegionExcluded))
            continue;
        const int32_t number = shape->amount;
        if (number <= 0 || number >= kMaxNumber)
            continue;
        ModelInstance* const* const digits = world->objectHolder->digitModels;
        const int32_t hundreds = number / 100;
        const int32_t tens = number % 100 / 10;
        ModelInstance* const first = hundreds > 0 ? digits[hundreds] : nullptr;
        ModelInstance* const second = tens > 0 ? digits[tens] : nullptr;
        ModelInstance* const third = digits[number % 10];
        if (!first && !second && !third)
            continue;
        if (shape->type <= kLevelShapePolygon)
            position = shape->center;
        out[count++] = new HologramEffect(world, nullptr, nullptr, first, second, third, 0.0f, 10.0f, 500.0f, 10.0f,
                                         20.0f, position, 0, 0, number);
    }
    return count;
}

// 0x823DE4B8. Hides the gate's object unless keepsGateShown, puts up the wanted region marks, flags each player's ride
// and the entities in its attached with 0x800000 if the level's endlessResources is set, and adds the gate's indicator.
void Unreferenced_823DE4B8(Objective* base)
{
    constexpr uint32_t kRideFlag = 0x800000;
    auto* const objective = static_cast<Objective3*>(base);
    GameWorld* const world = objective->world;
    if (!objective->keepsGateShown && objective->gate && objective->gate->entity)
        avatar_Hide(objective->gate->entity, 1);
    if (objective->marksRegion)
        objective->regionTexture = RegionTexture(world, objective->region, 1);
    if (objective->showsHolograms)
        objective->hologramCount = Unreferenced_helper_82543518(world, objective->scoreRegion, objective->holograms);
    if (objective->texturesScoreRegions)
    {
        for (LevelShape* shape = world->levelShapes.begin; shape < world->levelShapes.end; ++shape)
        {
            if (shape->id == static_cast<uint16_t>(objective->scoreRegion) && !(shape->flags & kRegionExcluded))
                *static_cast<RegionWalls**>(InlineArray_Push(&objective->scoreRegionTextures)) =
                    UsesStr_regiontexture_82543450(world, shape);
        }
    }
    WorldLevel* const level = objective->level;
    if (level->endlessResources)
    {
        for (int32_t i = 0; i < level->playerCount; ++i)
        {
            Entity* const player = world->level->playerEntities[i];
            if (!player || !player->ride)
                continue;
            Entity* const ride = player->ride;
            ride->vehicleState |= kRideFlag;
            for (Entity** it = ride->attached; it < ride->attachedEnd; ++it)
                (*it)->vehicleState |= kRideFlag;
        }
    }
    if (objective->gateIndicator && objective->indicators && objective->gate)
    {
        const ObjectivePoint* const gate = objective->gate;
        const Vec4 centre{gate->position[0], gate->position[1], gate->position[2], 0.0f};
        ForLocalPlayers([&](Profile* player) {
            HudIndicators_Add(world, objective->indicators, player, nullptr, &centre, objective->gateIndicator, 1, 0, nullptr,
                              false);
        });
    }
}

// 0x823DE738
void Unreferenced_823DE738(Objective* base)
{
    auto* const objective = static_cast<Objective3*>(base);
    ReleaseKind3(objective);
    ReleaseHolograms(objective);
    ReleaseTextures(objective);
}

// 0x823DEAD8. The object takes the gate with it when it's the gate's object; it leaves the list and the players'
// entities either way.
void Unreferenced_helper_823DEAD8(Objective3* objective, const void* object)
{
    if (objective->gate && objective->gate->entity == object)
    {
        Mem_Free(objective->gate);
        objective->gate = nullptr;
    }
    if (Array* const entries = objective->objects)
    {
        auto* end = reinterpret_cast<Objective3Entry*>(entries->end);
        for (auto* it = reinterpret_cast<Objective3Entry*>(entries->begin); it < end; ++it)
        {
            if (it->object == object)
            {
                Array_RemoveElement(entries, it);
                --it;
                --end;
            }
        }
    }
    for (Objective3Player& player : objective->players)
    {
        if (player.heldEntity == object)
            player.heldEntity = nullptr;
    }
}

// 0x823DE870
void Unreferenced_823DE870(Objective* base, const WorldMessage* message)
{
    if (message->type == kObjMsgSceneAvatarRemoved)
        Unreferenced_helper_823DEAD8(static_cast<Objective3*>(base),
                                     static_cast<const WorldMessageObject*>(message)->object);
}

// Kind 4: each object counts for a player while it's in the region, or out of it; online a side state on the game
// object and the objects' creators decide whose it is.
// objMsgId_Avatar_SetGlow, 28 bytes on the Xbox.
struct GlowMessage : WorldMessage
{
    uint32_t colour; // 0x04, the colour
    int32_t isOn;    // 0x08
    int32_t pulses;  // 0x0C
    float seconds;   // 0x10
    int32_t once;    // 0x14
    float strength;  // 0x18
};
// objMsgId_Object_GetVelocity, 32 bytes on the Xbox.
struct VelocityMessage : WorldMessage
{
    uint8_t unk04[0xC];
    Vec4 velocity; // 0x10, the velocity
};
using CollectedMessage = WorldMessageCollectedObject;
// objMsgId_Object_GetGameRef, 8 bytes on the Xbox.
struct GameRefMessage : WorldMessage
{
    uint32_t elementMask; // 0x04, bits matched against the level's gameRef
};
// objMsgId_Object_GetCreatorPlayerId.
struct CreatorMessage : WorldMessage
{
    Profile* player; // 0x04
    int32_t unk08;   // 0x08, avatar_HandleMessage sets it
};
// objMsgId_Banjo_Challenge_BeginCollecting, 12 bytes on the Xbox.
struct BeginCollectingMessage : WorldMessage
{
    int32_t regionIndicator;     // 0x04, the region's indicator type
    HudIndicatorSet* indicators; // 0x08, the objective's indicators
};
// objMsgId_Banjo_Scene_DetachAvatar, 8 bytes on the Xbox.
struct DetachAvatarMessage : WorldMessage
{
    WorldObject7FC* object; // 0x04
};
// objMsgId_Banjo_Challenge_MultiPlayerGetLastContactID, 12 bytes on the Xbox.
struct LastContactMessage : WorldMessage
{
    uint8_t hasAnswer; // 0x04, set by an object that answers
    uint8_t unk05[3];
    Profile* player; // 0x08, the player
};

// The tint's settings; the Xbox keeps them as data that nothing writes.
int32_t g_objectTintOn = 1;         // 0x82D8F95C
uint8_t g_objectTintLowByte = 0xFF; // 0x82D8F963
int32_t g_objectTintPulse = 1;      // 0x82D8F964
int32_t g_objectTintOnce = 0;       // 0x82D8F968
float g_objectTintStrength = 0.05f; // 0x82D8F96C
float g_objectTintScale = 2.0f;     // 0x82D8F970

// Tints the entity the colour with g_objectTintLowByte for its low byte.
void Tint(Entity* entity, uint32_t colour, float scale)
{
    const uint32_t tint = (colour & 0xFFFFFF00) | g_objectTintLowByte;
    Common_util_8229D7C8(entity, g_objectTintOn, tint, g_objectTintStrength, 1.0f, scale, g_objectTintOnce, g_objectTintPulse);
    if (!g_objectTintOn)
    {
        Color_UnpackArgb(tint, &entity->colour.x);
        Common_util_825299F8(entity);
    }
}

WorldLevel* GameLevel(MultiplayerObject* game)
{
    return static_cast<LevelGameObject*>(game)->gameLevel;
}

// The game object's side state: a flag, the level's roundIndex, a player value and a side.
void ReadGameSide(MultiplayerObject* game, uint32_t* fields)
{
    TeamScorerField_util(&LevelGameFields(game)->teamScorer, fields);
}

// 0x823D6F40. Whether the game object's side state is set for the level's roundIndex.
bool Unreferenced_helper_823D6F40(MultiplayerObject* game)
{
    const int32_t groupNumber = GameLevel(game)->roundIndex;
    uint32_t fields[15] = {};
    ReadGameSide(game, fields);
    return fields[0] && static_cast<int32_t>(fields[1]) == groupNumber;
}

// 0x824B2C18. Whether the player's 1-byte field holds groupNumber plus 1 and the side.
bool Unreferenced_helper_824B2C18(MultiplayerObject* player, int32_t groupNumber, int32_t side)
{
    static constexpr int32_t kWidths[2] = {5, 1};
    uint8_t bytes[16];
    SlavePlayerFields(player)->objectGroupId.vf15(bytes);
    BitStream stream{0, 0, bytes, 1, bytes, 1};
    uint32_t values[2];
    for (int i = 0; i < 2; ++i)
        values[i] = static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, kWidths[i]));
    return static_cast<int32_t>(values[0]) == groupNumber + 1 && static_cast<int32_t>(values[1]) == side;
}

// 0x823DB2B8. The Xbox keeps the nearest distance to the position but returns the slot of the last net player
// whose entityObject has a linked object.
int32_t Unreferenced_helper_823DB2B8(const Vec4* position)
{
    int32_t slot = 0;
    float nearest = std::numeric_limits<float>::max();
    MultiplayerObjectCursor cursor;
    for (Common_util_823D7F58(&cursor); !Common_util_82267030(&cursor); ++cursor.current)
    {
        const MultiplayerObject* const player = cursor.current->second;
        if (!player->entityObject || !player->entityObject->linkedObject)
            continue;
        const Vec4 offset = Minus(reinterpret_cast<const Entity*>(player->entityObject->linkedObject)->position, *position);
        const float distance = std::sqrt(Dot3(offset, offset));
        if (nearest >= distance)
            nearest = distance;
        slot = player->playerValue;
    }
    return slot;
}

// 0x823DA900. Sets whether the object counts for the player, with its points; with countsOnce it's then counted for
// good, else it glows when glowsWhenCounted asks.
void Unreferenced_shared_823DA900(Objective4* objective, Objective4Entry* entry, bool counts, Profile* player)
{
    const uint32_t value = Session_LookupPlayerValue(player);
    entry->isCounted[value] = counts;
    if (!counts)
    {
        entry->points[value] = 0;
        entry->isScored[value] = 0;
        if (entry->object)
            entry->countedForGood[value] = 0;
        return;
    }
    if (objective->pointsEach == -1)
    {
        WorldMessageScoreContribution reply;
        WorldMessage_Init(&reply, kObjMsgObjectGetScoreContribution);
        entry->object->vf3(&reply);
        entry->points[value] = reply.points;
    }
    else
        entry->points[value] = objective->pointsEach;
    if (objective->countsOnce)
        entry->countedForGood[Session_LookupPlayerValue(player)] = 1;
    if (!objective->countsOnce && objective->glowsWhenCounted)
    {
        GlowMessage glow;
        WorldMessage_Init(&glow, kObjMsgAvatarSetGlow);
        glow.isOn = 1;
        glow.pulses = 1;
        glow.once = 1;
        glow.seconds = 1.0f;
        glow.strength = 0.15f;
        glow.colour = static_cast<uint32_t>(objective->glowColour) | 0xFF;
        entry->object->vf3(&glow);
    }
}

// 0x823DA560. Online: drops the region's avatar outside a team game when playersInRound is clear at side, tints it its
// side's colour with tintsAvatar and each object its player's with tintsObjects.
void FnTable82100A40_util_823DA560(Objective4* objective)
{
    auto found = g_regionAvatars.find(static_cast<uint32_t>(objective->region));
    if (found != g_regionAvatars.end() && objective->side != -1 && !Multiplayer_IsTeamGame() &&
        !objective->level->playersInRound[objective->side])
    {
        Entity* const avatar = found->second;
        if (!avatar->removalLink.prev)
            Common_util_82384340(avatar, 0);
        g_regionAvatars.erase(found);
        found = g_regionAvatars.end();
    }
    if (objective->tintsAvatar && found != g_regionAvatars.end() && objective->side != -1)
    {
        uint32_t colour = 0xFF;
        bool known = false;
        if (Multiplayer_IsTeamGame())
        {
            colour = g_playerColours[g_sideColours[objective->side]];
            known = true;
        }
        else if (const MultiplayerObject* const player = NetPlayer_FindBySlot(objective->side))
        {
            Common_util_824B2B48(&colour, player);
            known = true;
        }
        float scale = g_objectTintScale;
        if (known)
        {
            uint32_t index = 0;
            while (g_playerColours[index] != colour)
            {
                if (++index >= 8)
                {
                    index = 0;
                    break;
                }
            }
            scale = g_liveGameTypes.colours[index].tintScale;
        }
        Tint(found->second, colour, scale);
    }
    if (!objective->tintsObjects)
        return;
    for (auto* entry = InlineArray_Begin<Objective4Entry>(objective->entries);
         entry < InlineArray_End<Objective4Entry>(objective->entries); ++entry)
    {
        if (!entry->object)
            continue;
        auto* const entity = reinterpret_cast<Entity*>(entry->object);
        const MultiplayerObject* const player =
            entity->onlineOwner ? NetPlayer_FindBySlot(static_cast<int32_t>(Session_LookupPlayerValue(entity->onlineOwner)))
                           : nullptr;
        if (!player)
            continue;
        uint32_t colour;
        Common_util_824B2B48(&colour, player);
        Tint(entity, colour, g_objectTintScale);
    }
}

// 0x823DB678. Online, a type 178 or 173 indicator on a type 200 object steps up by its score contribution plus 1.
int32_t Unreferenced_shared_823DB678(const Objective4* objective, const Objective4Entry* entry)
{
    constexpr int32_t kScoredObjectType = 200;
    const int32_t type = objective->objectIndicator;
    if (!g_isOnline || entry->object->tag != kScoredObjectType || (type != 178 && type != 173))
        return type;
    WorldMessageScoreContribution reply;
    WorldMessage_Init(&reply, kObjMsgObjectGetScoreContribution);
    entry->object->vf3(&reply);
    return reply.points + objective->objectIndicator + 1;
}

// 0x823DB3F8. Online with creatorOnly: whether the player made the object, or in a team game shares its maker's side.
bool Unreferenced_shared_823DB3F8(const Objective4* objective, Profile* player, WorldObject7FC* object)
{
    if (!g_isOnline || !objective->creatorOnly)
        return true;
    CreatorMessage creator;
    WorldMessage_Init(&creator, kObjMsgObjectGetCreatorPlayerId);
    object->vf3(&creator);
    if (!Multiplayer_IsTeamGame())
        return creator.player == player;
    const WorldLevel* const level = objective->level;
    const int32_t side = level->players[Session_LookupPlayerValue(player)].side;
    return level->players[Session_LookupPlayerValue(creator.player)].side == side;
}

// 0x823DAA48. Online: settles whether the object counts for the player by its creator, the player's side and the
// game object's side state. The Xbox doesn't check that the player has a net player for sideOnly.
void Unreferenced_helper_823DAA48(Objective4* objective, Objective4Entry* entry, Profile* player)
{
    if (!g_isOnline)
        return;
    if (!entry->object)
    {
        Unreferenced_shared_823DA900(objective, entry, false, player);
        return;
    }
    WorldLevel* const level = objective->level;
    const uint32_t value = Session_LookupPlayerValue(player);
    const int32_t groupNumber = level->roundIndex;
    if (objective->usesSideState)
    {
        MultiplayerObjectCursor cursor;
        for (Common_util_823D7F58(&cursor); !Common_util_82267030(&cursor); ++cursor.current)
        {
            if (!Unreferenced_helper_824B2C18(cursor.current->second, groupNumber, objective->side))
                continue;
            for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
            {
                if (g_session.players[i])
                    Unreferenced_shared_823DA900(objective, entry, true, g_session.players[i]);
            }
            break;
        }
    }
    if (!entry->isCounted[value])
        return;
    WorldObject7FC* const object = entry->object;
    if (IsLocal(object))
    {
        DetachAvatarMessage detach;
        WorldMessage_Init(&detach, kObjMsgBanjoSceneDetachAvatar);
        detach.object = object;
        if (object->world)
            Common_util_8220B828(object->world, &detach);
    }
    if (objective->creatorOnly)
    {
        CreatorMessage creator;
        WorldMessage_Init(&creator, kObjMsgObjectGetCreatorPlayerId);
        object->vf3(&creator);
        Profile* owner = creator.player;
        if (Multiplayer_IsTeamGame())
        {
            const int32_t side = level->playerSides[Session_LookupPlayerValue(owner)];
            for (uint32_t i = 0; i < 8; ++i)
            {
                const uint32_t other = (Session_LookupPlayerValue(owner) + i) & 7;
                if (!level->playersInRound[other])
                    continue;
                Profile* const candidate = Session_FindPlayerByValue(static_cast<int32_t>(other));
                if (level->playerSides[Session_LookupPlayerValue(candidate)] == side)
                {
                    owner = candidate;
                    break;
                }
            }
        }
        if (player != owner)
            Unreferenced_shared_823DA900(objective, entry, false, player);
    }
    if (entry->isCounted[value] && objective->sideOnly)
    {
        const MultiplayerObject* const net = NetPlayer_FindBySlot(static_cast<int32_t>(value));
        const int32_t side = !net ? -1 : Multiplayer_IsTeamGame() ? static_cast<uint8_t>(net->side) : net->playerValue;
        if (objective->side != side)
            Unreferenced_shared_823DA900(objective, entry, false, player);
    }
    if (entry->isCounted[value] && objective->usesSideState)
    {
        MultiplayerObject* const game = level->netGame;
        WorldMessagePosition where;
        WorldMessage_Init(&where, kObjMsgObjectGetPosition);
        object->vf3(&where);
        const Vec4 position = where.position;
        if (WorldHook4_util_82353878() && !Unreferenced_helper_823D6F40(game))
        {
            if (object->netObject)
                Common_util_8267F188(object->netObject);
            if (IsLocal(object))
            {
                LastContactMessage contact;
                WorldMessage_Init(&contact, kObjMsgBanjoChallengeMultiPlayerGetLastContactID);
                contact.hasAnswer = 0;
                contact.player = nullptr;
                object->vf3(&contact);
                if (!contact.hasAnswer)
                    contact.player = Session_FindPlayerByValue(Unreferenced_helper_823DB2B8(&position));
                if (level->playersInRound[Session_LookupPlayerValue(contact.player)])
                {
                    const uint32_t fields[15] = {1, static_cast<uint32_t>(GameLevel(game)->roundIndex),
                                                 Session_LookupPlayerValue(contact.player),
                                                 static_cast<uint32_t>(objective->side)};
                    TeamScorerField_util_823D7E20(&LevelGameFields(game)->teamScorer, fields);
                }
            }
        }
        if (MultiplayerObject* const net = NetPlayer_FindByProfile(player))
        {
            static constexpr int32_t kWidths[2] = {5, 1};
            const uint32_t values[2] = {static_cast<uint32_t>(groupNumber + 1), static_cast<uint32_t>(objective->side)};
            uint8_t bytes[8];
            bytes[0] = 0;
            BitStream stream{0, 0, bytes, 1, bytes, 1};
            for (int i = 0; i < 2; ++i)
                BitStream_WriteBits(&stream, values[i], kWidths[i]);
            EntityAvatarTerroriumMudMonster_util_822B5270(&SlavePlayerFields(net)->objectGroupId, bytes);
        }
        if (!Unreferenced_helper_823D6F40(game))
        {
            entry->isScored[value] = 0;
            return;
        }
        uint32_t fields[15] = {};
        ReadGameSide(game, fields);
        if (static_cast<int32_t>(fields[3]) != objective->side)
        {
            Unreferenced_shared_823DA900(objective, entry, false, player);
            return;
        }
        if (WorldHook4_util_82353878() && !level->playersInRound[fields[2]])
        {
            const uint32_t update[15] = {1, static_cast<uint32_t>(GameLevel(game)->roundIndex),
                                         static_cast<uint32_t>(Unreferenced_helper_823DB2B8(&position)),
                                         static_cast<uint32_t>(objective->side)};
            TeamScorerField_util_823D7E20(&LevelGameFields(game)->teamScorer, update);
            entry->isScored[value] = 0;
            return;
        }
        if (value != fields[2])
        {
            Unreferenced_shared_823DA900(objective, entry, false, player);
            return;
        }
        Unreferenced_shared_823DA900(objective, entry, true, player);
        entry->isScored[value] = 1;
    }
    if (entry->isCounted[value] && entry->isScored[value] && entry->object)
    {
        if (entry->object->netObject)
            Common_util_8267F188(entry->object->netObject);
        entry->isScored[value] = IsLocal(entry->object);
    }
}

// 0x823DB1C0. Takes the region's indicator off the local players and lets its texture go.
void Unreferenced_helper_823DB1C0(Objective4* objective)
{
    if (objective->region)
    {
        const LevelShape* const region = FindShape(objective->world, objective->region);
        if (region && objective->regionIndicator)
        {
            const Vec4 position = RegionMark(region);
            ForLocalPlayers([&](Profile* player) {
                HudIndicators_Remove(objective->indicators, player, nullptr, &position);
            });
        }
    }
    ReleaseTexture(objective->regionTexture);
}

// 0x823DB4B0. Online, until the game object's wasTimeoutChecked is set: a local object the player hasn't counted for
// good that stays out of g_timedRegion's region over 5 seconds has its net object's state bits reset.
void Unreferenced_helper_823DB4B0(Objective4* objective, WorldLevel* level, Profile* player)
{
    constexpr uint32_t kTimeout = 5000;
    constexpr uint32_t kRegionFlag20000 = 0x20000;
    const uint32_t value = Session_LookupPlayerValue(player);
    MultiplayerObject* const game = level->netGame;
    if (game->wasTimeoutChecked || g_timedRegion == -1)
        return;
    const LevelShape* const region = FindShape(objective->world, g_timedRegion);
    if (!region)
        return;
    const bool always = (region->flags & kRegionFlag20000) != 0;
    const auto now = static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds());
    for (auto* entry = InlineArray_Begin<Objective4Entry>(objective->entries);
         entry < InlineArray_End<Objective4Entry>(objective->entries); ++entry)
    {
        WorldObject7FC* const object = entry->object;
        if (entry->countedForGood[value] || !object)
            continue;
        const Vec4 position = reinterpret_cast<const Entity*>(object)->position;
        if (LevelShape_ContainsPoint(&position, region))
        {
            entry->outsideSince = 0;
            continue;
        }
        if (!entry->outsideSince)
        {
            entry->outsideSince = now;
            continue;
        }
        const uint32_t stamp = object->netObject ? static_cast<uint32_t>(object->netObject->lastTouchTime) : 0;
        const uint32_t elapsed = now - entry->outsideSince;
        if (!always && now - stamp < elapsed)
        {
            entry->outsideSince = now;
            continue;
        }
        if (elapsed <= kTimeout || !IsLocal(object))
            continue;
        if (MultiplayerObject* const net = object->netObject)
        {
            NetObj_WriteStateBits(net, false, true, true, false);
            net->isResetting = 1;
            net->hasSignalledWarp = 0;
        }
        entry->outsideSince = 0;
    }
    game->wasTimeoutChecked = 1;
}

// 0x823D9490
void InlineArray_Init_thunk_823D9490(Objective* base)
{
    InlineArray_Init(&static_cast<Objective4*>(base)->entries, sizeof(Objective4Entry), 10, 0);
}

// 0x823D94A8. Counts each object in the region (or out of it, by countsInside) and slow enough for the player; done at
// targetCount counted, failed at failCount gone uncounted. Offline only the player that collected an object scores it.
int32_t Unreferenced_823D94A8(Objective* base, int32_t, GameWorld*, Entity* entity, Profile* player, float)
{
    auto* const objective = static_cast<Objective4*>(base);
    if (g_isOnline)
    {
        FnTable82100A40_util_823DA560(objective);
        Unreferenced_helper_823DB4B0(objective, objective->level, player);
    }
    const uint32_t value = Session_LookupPlayerValue(player);
    if (value >= 8)
        return 0;
    AssetId asset;
    NamedAssets_Find("pointless_collecting", &asset);
    const bool pointless = Movie_SameAsset(&objective->level->gameId, &asset);
    if (!objective->countsOnce && !pointless)
    {
        objective->totals[value].points = 0;
        objective->totals[value].count = 0;
        for (auto& sides : objective->pointsBySide)
            sides[0] = sides[1] = 0;
    }
    InlineArray& entries = objective->entries;
    for (auto* entry = InlineArray_Begin<Objective4Entry>(entries); entry < InlineArray_End<Objective4Entry>(entries);
         ++entry)
    {
        const LevelShape* region = nullptr;
        if (!entry->countedForGood[value] && (!entry->isCounted[value] || !objective->countsOnce))
        {
            WorldMessagePosition where;
            WorldMessage_Init(&where, kObjMsgObjectGetPosition);
            entry->object->vf3(&where);
            if (objective->dialogDistance != 0.0f && objective->dialog && !objective->wasDialogPlayed && Common_util_82206CB0(entity))
            {
                const Vec4 offset = Minus(entity->position, where.position);
                if (std::sqrt(Dot3(offset, offset)) < objective->dialogDistance)
                {
                    Common_util_823F0890(objective->world->level->dialogQueue, &objective->dialog, 0, player, "", 1,
                                         nullptr, 0, nullptr, 0, 0, 0, 0);
                    objective->wasDialogPlayed = 1;
                }
            }
            if (objective->region)
            {
                region = LevelShapes_FindByIdContainingPoint(&objective->world->levelShapes, &where.position,
                                                             objective->region, false);
                const bool placed = objective->countsInside ? region != nullptr : region == nullptr;
                bool slow = true;
                if (objective->needsSlow)
                {
                    VelocityMessage velocity;
                    WorldMessage_Init(&velocity, kObjMsgObjectGetVelocity);
                    entry->object->vf3(&velocity);
                    slow = std::sqrt(Dot3(velocity.velocity, velocity.velocity)) <= objective->slowSpeed;
                }
                Unreferenced_shared_823DA900(objective, entry, placed && slow, player);
            }
        }
        entry->isScored[value] = entry->isCounted[value];
        Unreferenced_helper_823DAA48(objective, entry, player);
        if (!g_isOnline && entry->isScored[value] && entry->collector != -1 &&
            entry->collector != static_cast<int32_t>(value))
            entry->isScored[value] = 0;
        if (!entry->isScored[value])
            continue;
        if (!Multiplayer_IsTeamGame() || objective->side == -1)
            objective->totals[value].points += entry->points[value];
        else
            objective->pointsBySide[Session_LookupPlayerValue(player)][objective->side] += entry->points[value];
        if (WorldObject7FC* const object = entry->object)
        {
            CollectedMessage collected;
            WorldMessage_Init(&collected, kObjMsgBanjoChallengeCollectedObject);
            collected.collector = nullptr;
            collected.region = region;
            collected.object = object;
            collected.unk10 = objective->objectsVanish && !g_isOnline;
            collected.wasCounted = 1;
            object->vf3(&collected);
            if (g_isOnline && objective->objectsVanish)
            {
                if (objective->objectsReturn)
                {
                    if (MultiplayerObject* const net = object->netObject)
                    {
                        NetObj_WriteStateBits(net, false, true, true, objective->pointsEach == -1);
                        net->isResetting = 1;
                        net->hasSignalledWarp = 0;
                    }
                }
                else if (MultiplayerObject* const net = object->netObject)
                    NetObj_WriteStateBits(net, true, true, true, false);
            }
        }
        ++objective->totals[value].count;
        if (pointless)
            Unreferenced_shared_823DA900(objective, entry, false, player);
        if (entry->countedForGood[value])
        {
            ForLocalPlayers([&](Profile* local) {
                if (entry->object)
                    HudIndicators_Remove(objective->indicators, local, reinterpret_cast<Object*>(entry->object), nullptr);
            });
            if (!entry->isCounted[value])
                ++objective->pointlessCount;
            InlineArray_Remove(&entries, entry);
            --entry;
        }
        if (objective->countedEffect[0])
        {
            GameWorld* const world = objective->world;
            const auto* const avatar = static_cast<const Entity*>(world->background);
            if (avatar && avatar->model)
                Common_util_823A8DB8(world, reinterpret_cast<ModelInstance*>(avatar->model), objective->countedEffect,
                                     8.0f);
        }
        if (!g_isOnline && objective->targetCount &&
            static_cast<uint32_t>(objective->totals[value].count) >= static_cast<uint32_t>(objective->targetCount))
        {
            Unreferenced_helper_823DB1C0(objective);
            return 1;
        }
    }
    if (g_isOnline && objective->targetCount &&
        static_cast<uint32_t>(objective->totals[value].count) >= static_cast<uint32_t>(objective->targetCount))
    {
        Unreferenced_helper_823DB1C0(objective);
        return 1;
    }
    if (!objective->failCount || objective->pointlessCount < objective->failCount)
        return 0;
    return 2;
}

// 0x823D9B08. Online, also takes the region's avatar out.
void Unreferenced_823D9B08(Objective* base)
{
    auto* const objective = static_cast<Objective4*>(base);
    InlineArray_Free(&objective->entries);
    ReleaseTexture(objective->regionTexture);
    if (!g_isOnline)
        return;
    const auto found = g_regionAvatars.find(static_cast<uint32_t>(objective->region));
    if (found == g_regionAvatars.end())
        return;
    Common_util_82384340(found->second, 0);
    g_regionAvatars.erase(found);
}

// 0x823DA178
int32_t Unreferenced_823DA178(Objective* base, Profile* player)
{
    return static_cast<Objective4*>(base)->totals[Session_LookupPlayerValue(player)].points;
}

// 0x823DA1B8
void Unreferenced_823DA1B8(Objective* base, Profile* player, int32_t* out)
{
    const auto* const objective = static_cast<Objective4*>(base);
    const int32_t team = objective->level->players[Session_LookupPlayerValue(player)].side;
    const uint32_t value = Session_LookupPlayerValue(player);
    if (objective->side == -1)
    {
        out[team] = objective->totals[value].points;
        return;
    }
    out[0] = objective->pointsBySide[value][0];
    out[1] = objective->pointsBySide[value][1];
}

// 0x823DB090. Follows an object with flag 1 or 2 whose game ref shares a bit with the level's gameRef, marking it
// for the local players. The Xbox leaves the new entry's outsideSince unset; the port clears it.
void Unreferenced_helper_823DB090(Objective4* objective, WorldObject7FC* object)
{
    if (!(object->typeBits & 3))
        return;
    GameRefMessage ref;
    WorldMessage_Init(&ref, kObjMsgObjectGetGameRef);
    object->vf3(&ref);
    if (!(static_cast<uint32_t>(objective->level->gameRef) & ref.elementMask))
        return;
    auto* const entry = static_cast<Objective4Entry*>(InlineArray_Push(&objective->entries));
    entry->object = object;
    for (int32_t i = 0; i < 8; ++i)
    {
        entry->isCounted[i] = 0;
        entry->countedForGood[i] = 0;
        entry->isScored[i] = 0;
        entry->points[i] = 0;
    }
    entry->collector = -1;
    entry->outsideSince = 0;
    if (!objective->objectIndicator || !objective->indicators)
        return;
    const int32_t type = Unreferenced_shared_823DB678(objective, entry);
    ForLocalPlayers([&](Profile* player) {
        if (Unreferenced_shared_823DB3F8(objective, player, object))
            HudIndicators_Add(objective->world, objective->indicators, player, reinterpret_cast<Object*>(object), nullptr,
                              type, 1, 0, nullptr, false);
    });
}

// 0x823D9BF0. Marks the region for the local players (online, those on side's side) and the objects nobody has
// counted for good with flag 1, then tells the world collecting has begun.
void Unreferenced_823D9BF0(Objective* base)
{
    auto* const objective = static_cast<Objective4*>(base);
    GameWorld* const world = objective->world;
    const LevelShape* const region = objective->region ? FindShape(world, objective->region) : nullptr;
    if (objective->regionIndicator && objective->indicators && region)
    {
        const Vec4 position = RegionMark(region);
        ForLocalPlayers([&](Profile* player) {
            bool shown = true;
            if (g_isOnline && objective->level->playersInRound[Session_LookupPlayerValue(player)])
            {
                const MultiplayerObject* const net = NetPlayer_FindByProfile(player);
                const bool any = objective->side == -1;
                if (Multiplayer_IsTeamGame())
                    shown = any || static_cast<uint8_t>(net->side) == objective->side;
                else
                    shown = any || net->playerValue == objective->side;
            }
            if (shown)
                HudIndicators_Add(world, objective->indicators, player, nullptr, &position, objective->regionIndicator, 1, 0,
                                  nullptr, false);
        });
    }
    if (objective->objectIndicator && objective->indicators)
    {
        for (auto* entry = InlineArray_Begin<Objective4Entry>(objective->entries);
             entry < InlineArray_End<Objective4Entry>(objective->entries); ++entry)
        {
            bool counted = false;
            for (const uint8_t done : entry->countedForGood)
                counted = counted || done;
            if (counted || !(entry->object->typeBits & 1))
                continue;
            const int32_t type = Unreferenced_shared_823DB678(objective, entry);
            ForLocalPlayers([&](Profile* player) {
                if (Unreferenced_shared_823DB3F8(objective, player, entry->object))
                    HudIndicators_Add(world, objective->indicators, player, reinterpret_cast<Object*>(entry->object),
                                      nullptr, type, 1, 0, nullptr, false);
            });
        }
    }
    BeginCollectingMessage begin;
    WorldMessage_Init(&begin, kObjMsgBanjoChallengeBeginCollecting);
    begin.regionIndicator = objective->regionIndicator;
    begin.indicators = objective->indicators;
    Common_util_8220B828(world, &begin);
}

// 0x823D9EA8
void Unreferenced_823D9EA8(Objective* base)
{
    ReleaseTexture(static_cast<Objective4*>(base)->regionTexture);
}

// 0x823D9EC8. A warped object it doesn't follow yet, or one inserted once the group started, joins; a removed one
// is counted for good for every player; another objective's collection counts for every player.
void Unreferenced_823D9EC8(Objective* base, const WorldMessage* message)
{
    auto* const objective = static_cast<Objective4*>(base);
    WorldLevel* const level = objective->level;
    InlineArray& entries = objective->entries;
    if (message->type == kObjMsgAvatarMultiPlayerForceWarped)
    {
        auto* const object = static_cast<WorldObject7FC*>(static_cast<const WorldMessageObject*>(message)->object);
        bool known = false;
        for (auto* entry = InlineArray_Begin<Objective4Entry>(entries); entry < InlineArray_End<Objective4Entry>(entries);
             ++entry)
        {
            if (entry->object == object)
                known = true;
        }
        if (!known)
            Unreferenced_helper_823DB090(objective, object);
    }
    else if (message->type == kObjMsgSceneAvatarInserted)
    {
        if (objective->hasStarted)
            Unreferenced_helper_823DB090(
                objective, static_cast<WorldObject7FC*>(static_cast<const WorldMessageAvatarInserted*>(message)->object));
    }
    else if (message->type == kObjMsgSceneAvatarRemoved)
    {
        const void* const object = static_cast<const WorldMessageObject*>(message)->object;
        for (auto* entry = InlineArray_Begin<Objective4Entry>(entries); entry < InlineArray_End<Objective4Entry>(entries);
             ++entry)
        {
            if (entry->object != object)
                continue;
            for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
            {
                if (!g_session.players[i])
                    continue;
                entry->countedForGood[Session_LookupPlayerValue(g_session.players[i])] = 1;
                entry->object = nullptr;
            }
        }
        if (g_isOnline)
        {
            for (auto it = g_regionAvatars.begin(); it != g_regionAvatars.end(); ++it)
            {
                if (it->second == object)
                {
                    g_regionAvatars.erase(it);
                    break;
                }
            }
        }
    }
    else if (message->type == kObjMsgBanjoChallengeCollectedObject)
    {
        const auto* const collected = static_cast<const CollectedMessage*>(message);
        if (collected->wasCounted || !objective->hasStarted)
            return;
        for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
        {
            Profile* const player = g_session.players[i];
            if (!player)
                continue;
            for (auto* entry = InlineArray_Begin<Objective4Entry>(entries);
                 entry < InlineArray_End<Objective4Entry>(entries); ++entry)
            {
                if (entry->object != collected->object)
                    continue;
                for (uint32_t k = 0; k < level->sessionPlayerCount; ++k)
                {
                    if (collected->collector == level->playerEntities[k])
                        entry->collector = static_cast<int32_t>(k);
                }
                Unreferenced_shared_823DA900(objective, entry, true, player);
                break;
            }
        }
    }
}

// Kind 1: each player passes the points in order over the laps, then gets timeAfterDone before the result counts.
// objMsgId_Banjo_Challenge_CheckpointPassed, 16 bytes on the Xbox.
struct CheckpointMessage : WorldMessage
{
    uint16_t elementId; // 0x04, the point's element
    int32_t lap;        // 0x08, the lap, from 1
    Objective1* sender; // 0x0C, the objective that sent it
};
// objMsgId_Avatar_BeingHidden and objMsgId_Banjo_Avatar_Gate_FadeOut, 8 bytes on the Xbox.
struct SlotMessage : WorldMessage
{
    int32_t slot; // 0x04, the player slot
};
// objMsgId_Actor_MoodReaction, 16 bytes on the Xbox.
struct MoodMessage : WorldMessage
{
    int32_t mood; // 0x04
    int32_t unk08;
    int32_t actsOut; // 0x0C
};
constexpr int32_t kObjMsgAvatarBeingHidden = 12;            // objMsgId_Avatar_BeingHidden
constexpr int32_t kObjMsgActorMoodReaction = 88;            // objMsgId_Actor_MoodReaction
constexpr int32_t kObjMsgBanjoAvatarGateFadeOut = 231;      // objMsgId_Banjo_Avatar_Gate_FadeOut
constexpr int32_t kObjMsgBanjoChallengeCheckpointPassed = 258; // objMsgId_Banjo_Challenge_CheckpointPassed
constexpr uint32_t kAchievement52 = 52;
constexpr double kMetresPerSecondToMph = 2.2369362920544; // dbl_82109F10

// Kind 1's tint settings; the Xbox keeps them as data that nothing writes.
int32_t g_ownerTintOn = 1;          // 0x82D8F8A8
uint8_t g_ownerTintLowByte = 0xFF;  // 0x82D8F8AF
int32_t g_ownerTintPulse = 0;       // 0x82D8F8B0
int32_t g_ownerTintOnce = 0;        // 0x82D8F8B4
float g_ownerTintStrength = 0.128f; // 0x82D8F8B8
float g_ownerTintScale = 0.782f;    // 0x82D8F8BC

ObjectivePoint* PointAt(const Objective1* objective, int32_t passed)
{
    return &objective->points->data[passed % objective->points->count];
}

Vec4 PointPosition(const ObjectivePoint* point)
{
    return Vec4{point->position[0], point->position[1], point->position[2], 0.0f};
}

// InSpan with the span grown by the margin at both ends.
bool InSpan(float value, float a, float b, float margin)
{
    return a > b ? value >= b - margin && value < a + margin : value >= a - margin && value < b + margin;
}

// The point through the matrix's rows, its w taken as 1.
Vec4 Transform(const Matrix44& m, const Vec4& p)
{
    const auto column = [&](float Vec4::*c) {
        return ((m.r[3].*c + m.r[2].*c * p.z) + m.r[1].*c * p.y) + m.r[0].*c * p.x;
    };
    return Vec4{column(&Vec4::x), column(&Vec4::y), column(&Vec4::z), column(&Vec4::w)};
}

// The world's scaled frame time while its clock runs.
float WorldStep(const GameWorld* world)
{
    return world->clock.stopTime <= 0.0f ? world->clock.timeScale * g_frameTime : 0.0f;
}

// The replay entry being kept for the entity's player, or null.
PlayerRewind* ReplayEntry(ReplayPlayerStreams* list, const Entity* entity)
{
    for (PlayerRewind& entry : list->entries)
    {
        if (entry.isActive && entry.playerSlot == Player_SlotFromController(entity->player))
            return &entry;
    }
    return nullptr;
}

// The first of the objects whose onlineOwner is the player, or offline the first; null without one.
Entity* PlayerObject(const Array* objects, const Profile* player)
{
    for (Entity** it = Begin<Entity>(objects); it < End<Entity>(objects); ++it)
    {
        if ((*it)->onlineOwner == player || !g_isOnline)
            return *it;
    }
    return nullptr;
}

// The level's type 1 record, or null.
const Record* StartRecord(const WorldLevel* level)
{
    const Record* start = level->gameRecords;
    while (start && start->type != kRecordEnd && start->type != kRecordStart)
        start = NextRecord(start);
    return start && start->type == kRecordStart ? start : nullptr;
}

void SendTo(Entity* entity, void* message)
{
    reinterpret_cast<WorldActorObject*>(entity)->vf3(message);
}

// Lets go of the level's clockHolds for each player value holding it.
void ReleaseHolds(Objective1* objective)
{
    for (Objective1Entry& entry : objective->players)
    {
        if (entry.holdsLevelTime)
        {
            --objective->level->clockHolds;
            entry.holdsLevelTime = 0;
        }
    }
}

// 0x823E4AB8. Makes the indicators and the points' block, keeps the record's values and clears each player value's
// state; over more than one lap there's one point more to pass.
void FnTable82100A40_1_helper(Objective1* objective, int32_t count, float margin, int32_t testsPreviousPoint, int32_t score,
                              int32_t indicator, int32_t hidesUntilStart, int32_t hidesAllPoints, float time, int32_t laps, int32_t resetsPoints,
                              int32_t usesSpeedGates)
{
    objective->indicators = HudIndicators_CreateSet(&objective->world->level->indicators, 1);
    auto* const points =
        static_cast<Objective1Points*>(Mem_Alloc(sizeof(Objective1Points) + sizeof(ObjectivePoint) * count));
    points->data = reinterpret_cast<ObjectivePoint*>(points + 1);
    points->count = count;
    objective->margin = margin;
    objective->timeAfterDone = time;
    objective->points = points;
    objective->testsPreviousPoint = testsPreviousPoint;
    objective->scorePerPoint = score;
    objective->pointIndicator = indicator;
    objective->wasStarted = 0;
    objective->hidesUntilStart = hidesUntilStart;
    objective->hidesAllPoints = hidesAllPoints;
    objective->laps = laps;
    objective->resetsPoints = resetsPoints;
    objective->usesSpeedGates = usesSpeedGates;
    objective->pointsToPass = count * laps;
    if (laps > 1)
        objective->pointsToPass = count * laps + 1;
    for (Objective1Entry& entry : objective->players)
    {
        entry.progress = 0.0f;
        entry.timeLeft = -1.0f;
        entry.hasLastPosition = 0;
        entry.pointsPassed = 0;
        entry.result = 0;
        entry.holdsLevelTime = 0;
        entry.lastPosition = Vec4{};
        entry.wasUpdated = 0;
        entry.isTimeUp = 0;
        entry.pointsScored = 0;
        entry.unk30 = 0.0f;
    }
}

// 0x823E5A58. Online, tints each of objects's objects its player's colour with g_ownerTintLowByte for its low byte.
void FnTable82100A40_util_823E5A58(Objective1* objective)
{
    if (!g_isOnline || !objective->objects)
        return;
    for (Entity** it = Begin<Entity>(objective->objects); it < End<Entity>(objective->objects); ++it)
    {
        Entity* const entity = *it;
        const MultiplayerObject* const player =
            entity->onlineOwner ? NetPlayer_FindBySlot(static_cast<int32_t>(Session_LookupPlayerValue(entity->onlineOwner)))
                           : nullptr;
        if (!player)
            continue;
        uint32_t colour;
        Common_util_824B2B48(&colour, player);
        const uint32_t tint = (colour & 0xFFFFFF00) | g_ownerTintLowByte;
        Common_util_8229D7C8(entity, g_ownerTintOn, tint, g_ownerTintStrength, 1.0f, g_ownerTintScale, g_ownerTintOnce,
                             g_ownerTintPulse);
        if (!g_ownerTintOn)
        {
            Color_UnpackArgb(tint, &entity->colour.x);
            Common_util_825299F8(entity);
        }
    }
}

// 0x823E5540. Whether the position is in the point, grown by the margin: type 1 points are round, the rest boxes
// over x and z, deep along the point's facing.
bool UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E5540(const ObjectivePoint* point,
                                                                        const Vec4* position, float margin)
{
    const Vec4 centre = PointPosition(point);
    Vec4 first;
    Vec4 second;
    Group823D4BB0(point, &first, &second);
    const Vec4 depth = Scaled(
        Vector3_RotateByEuler(point->angles, Vec4{kVecNegUnitZ.x, kVecNegUnitZ.y, kVecNegUnitZ.z, kVecNegUnitZ.w}),
        point->halfExtent);
    if (point->shape == 1)
    {
        const Vec4 offset = Minus(*position, centre);
        return std::sqrt(Dot3(offset, offset)) < point->halfWidth + margin;
    }
    const Vec4 low = Minus(first, depth);
    const Vec4 high = Plus(second, depth);
    return InSpan(position->x, low.x, high.x, margin) && InSpan(position->z, low.z, high.z, margin);
}

// 0x823E5460. 2 once the entity, in a ride with vehicleState's 0x10 or on foot with its 0x80 flag, is in the point;
// with testsPreviousPoint, 0 when it's in neither the point nor the one before. 1 otherwise.
int32_t UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E5460(const Objective1* objective,
                                                                         const ObjectivePoint* point,
                                                                         const Entity* entity, uint32_t value)
{
    const Vec4 position = entity->position;
    const uint8_t flags = entity->body->flags->flags56;
    if (flags & 4)
    {
        if (!entity->ride || !(entity->ride->vehicleState & 0x10))
            return 1;
    }
    else if (!(flags & 0x80))
        return 1;
    if (UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E5540(point, &position, objective->margin))
        return 2;
    if (!objective->testsPreviousPoint)
        return 1;
    const int32_t passed = objective->players[value].pointsPassed;
    if (!passed)
        return 0;
    return UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E5540(&objective->points->data[passed - 1],
                                                                            &position, objective->margin)
               ? 1
               : 0;
}

// 0x823E5080. 2 once the entity crossed the gate since the last update within it (type 1 round, type 2 a box),
// grown by margin, at minSpeed's speed when usesSpeedGates asks; with check, also when more than one point is left.
int32_t UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E5080(Objective1* objective,
                                                                         const ObjectivePoint* gate,
                                                                         const Entity* entity, uint32_t value,
                                                                         bool check)
{
    const Vec4 centre = PointPosition(gate);
    Vec4 first;
    Vec4 second;
    Group823D4BB0(gate, &first, &second);
    const Vec4 normal =
        Vector3_RotateByEuler(gate->angles, Vec4{kVecNegUnitZ.x, kVecNegUnitZ.y, kVecNegUnitZ.z, kVecNegUnitZ.w});
    const Vec4 height = Scaled(
        Vector3_RotateByEuler(gate->angles, Vec4{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w}), gate->halfExtent);
    if (!entity)
        return 1;
    Objective1Entry& entry = objective->players[value];
    const Vec4 position = entity->position;
    const bool ahead = Dot3(Minus(position, first), normal) > 0.0f;
    const bool wasAhead = Dot3(Minus(entry.lastPosition, first), normal) > 0.0f;
    if (entry.hasLastPosition && ahead != wasAhead)
    {
        const Vec4 plane{normal.x, normal.y, normal.z, -Dot3(centre, normal)};
        Vec4 hit;
        if (Group82368388(&hit, plane, entry.lastPosition, position))
        {
            if (check && objective->pointsToPass - entry.pointsPassed > 1)
                return 2;
            const float margin = objective->margin;
            bool within = false;
            if (gate->shape == 1)
            {
                const Vec4 offset = Minus(hit, centre);
                within = !(std::sqrt(Dot3(offset, offset)) >= margin + gate->halfWidth);
            }
            else if (gate->shape == 2)
            {
                const Vec4 low = Minus(first, height);
                const Vec4 high = Plus(second, height);
                within = InSpan(hit.x, low.x, high.x, margin) && InSpan(hit.y, low.y, high.y, margin) &&
                         InSpan(hit.z, low.z, high.z, margin);
            }
            if (within)
            {
                const float speed = std::sqrt(Dot3(entity->velocity, entity->velocity));
                if (!objective->usesSpeedGates || gate->minSpeed == 0.0f ||
                    !(static_cast<float>(speed * kMetresPerSecondToMph) < gate->minSpeed))
                    return 2;
            }
        }
    }
    entry.lastPosition = position;
    entry.hasLastPosition = 1;
    return 1;
}

// 0x823E3A68. 0 while the object's sphereCentre, taken into the entity's ride's space, is inside the ride's box
// grown by the object's scaled sphereRadius; 1 otherwise, and on foot.
int32_t UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper(const Entity* entity, const Entity* object)
{
    if (!(entity->body->flags->flags56 & 4) || !entity->ride)
        return 1;
    const Entity* const ride = entity->ride;
    Vec4 min;
    Vec4 max;
    Common_util_822052E8(ride, &min, &max);
    const float margin = object->modelScale * object->sphereRadius * object->scaleZ;
    const Vec4 local = Transform(ride->inverseTransform, Transform(object->transform, object->sphereCentre));
    if (local.x <= min.x - margin || local.y <= min.y - margin || local.z <= min.z - margin)
        return 1;
    if (local.x >= max.x + margin || local.y >= max.y + margin || local.z >= max.z + margin)
        return 1;
    return 0;
}

// 0x823E5740. The player's done: timeLeft gets timeAfterDone and result the result, offline with time to give holding
// the level's clockHolds up. The player's net object notes whether the ride moves against its facing.
void Group8221A350_823E5740(Objective1* objective, Entity* entity, Profile* player, uint32_t value, int32_t result)
{
    Objective1Entry& entry = objective->players[value];
    entry.timeLeft = objective->timeAfterDone;
    entry.result = result;
    if (!g_isOnline && objective->timeAfterDone > 0.0f)
    {
        ++objective->level->clockHolds;
        entry.holdsLevelTime = 1;
    }
    if (MultiplayerObject* const net = NetPlayer_FindByProfile(player))
    {
        bool backward = false;
        if (entity->ride)
        {
            const Vec4 forward = Quat_Rotate(entity->rotation, Vec4{kVecUnitZ.x, kVecUnitZ.y, kVecUnitZ.z, 0.0f});
            backward = Dot3(forward, entity->velocity) < 0.0f;
            net->hasNoRide = 0;
        }
        else
            net->hasNoRide = 1;
        net->goesBackwards = backward;
    }
    entity->body->flags->flags88 &= ~0x40;
}

// 0x823E4BE8. Shows the points around the player's next again after it was put back one: the next gets state 3 and
// the two after 1 and 0; EntityAvatarPitStop_util takes the one three on and Group8221A350_8229D500 the one before.
void UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E4BE8(Objective1* objective,
                                                                       GameWorld* world, Profile* player,
                                                                       uint32_t value)
{
    ObjectivePoint* const data = objective->points->data;
    const int32_t count = objective->points->count;
    const int32_t passed = objective->players[value].pointsPassed;
    const int32_t index = passed % count;
    ObjectivePoint* const point = &data[index];
    if (objective->usesSpeedGates)
    {
        const float speed = point->minSpeed;
        if (MapScene* const scene = Common_util_822289D8(g_app->layoutStack, player))
            FnTable82100A40_util(scene, speed);
    }
    FnTable82100A40_util_823D4D20(point, 3, player);
    if (passed + 1 <= objective->pointsToPass - 1)
        FnTable82100A40_util_823D4D20(&data[(passed + 1) % count], 1, player);
    if (passed + 2 <= objective->pointsToPass - 1)
        FnTable82100A40_util_823D4D20(&data[(passed + 2) % count], 0, player);
    if (passed + 3 <= objective->pointsToPass - 1)
    {
        const int32_t far = (passed + 3) % count;
        if (index != far && data[far].entity)
            EntityAvatarPitStop_util(data[far].entity, static_cast<int32_t>(Player_SlotFromController(player)), 1);
    }
    if (passed > 0)
    {
        ObjectivePoint* const before = &data[(passed - 1) % count];
        FnTable82100A40_util_823D4D20(before, 0, player);
        if (before->entity)
            Group8221A350_8229D500(before->entity, world, static_cast<int32_t>(Player_SlotFromController(player)));
    }
}

// 0x823E4DC8. With hidesAllPoints clear, moves the points' states on once the player passed one: the passed one fades,
// the next gets 4 at the start, 5 as the last or 3, the one after 2 or 1; the one three back goes, two ahead shows.
void Group8221A350_823E4DC8(Objective1* objective, GameWorld* world, Profile* player, uint32_t value,
                            bool more)
{
    ObjectivePoint* const data = objective->points->data;
    const int32_t count = objective->points->count;
    if (objective->hidesAllPoints)
        return;
    const Objective1Entry& entry = objective->players[value];
    const int32_t slot = static_cast<int32_t>(Player_SlotFromController(player));
    const int32_t last = (entry.pointsPassed - 1) % count;
    const int32_t ahead = (entry.pointsPassed + 2) % count;
    const int32_t behind = (last - 1) % count;
    const int32_t span = ahead < behind ? ahead - behind + count : ahead - behind;
    ObjectivePoint* const lastPoint = &data[last];
    FnTable82100A40_util_823D4D20(lastPoint, 0, player);
    if (last == ahead)
        FnTable82100A40_util_823D4D20(lastPoint, 0, player);
    else if (!lastPoint->keepsState)
    {
        SlotMessage fade;
        WorldMessage_Init(&fade, kObjMsgBanjoAvatarGateFadeOut);
        fade.slot = slot;
        SendTo(lastPoint->entity, &fade);
    }
    const int32_t passed = entry.pointsPassed;
    ObjectivePoint* const point = &data[passed % count];
    const int32_t state = passed ? (objective->pointsToPass - passed != 1 ? 3 : 5) : 4;
    FnTable82100A40_util_823D4D20(point, state, player);
    if (objective->usesSpeedGates)
    {
        const float speed = point->minSpeed;
        if (MapScene* const scene = Common_util_822289D8(g_app->layoutStack, player))
            FnTable82100A40_util(scene, speed);
    }
    if (passed + 1 <= objective->pointsToPass - 1)
        FnTable82100A40_util_823D4D20(&data[(passed + 1) % count], objective->pointsToPass - passed == 2 ? 2 : 1, player);
    if (behind >= 0 && span > 2)
    {
        ObjectivePoint* const old = &data[behind];
        FnTable82100A40_util_823D4D20(old, 0, player);
        if (behind < count - 1 && old->entity)
            EntityAvatarPitStop_util(old->entity, slot, 1);
    }
    if (more && passed + 2 < objective->pointsToPass && ahead >= 0 && ahead <= count - 1 && data[ahead].entity)
        Group8221A350_8229D500(data[ahead].entity, world, slot);
}

// 0x823E5DD8. The player passed a point: its indicator goes and, with points left, the entity gets a mood reaction
// and the next shows. Past the last the player's done, and online the replay entry kept for it is emptied.
void Group8221A350_823E5DD8(Objective1* objective, GameWorld* world, Entity* entity, Profile* player)
{
    const uint32_t value = Session_LookupPlayerValue(player);
    Objective1Entry& entry = objective->players[value];
    const Vec4 passed = PointPosition(PointAt(objective, entry.pointsPassed));
    if (objective->indicators && Common_util_82206CB0(entity))
        HudIndicators_Remove(objective->indicators, player, nullptr, &passed);
    ++entry.pointsPassed;
    const int32_t left = objective->pointsToPass - entry.pointsPassed;
    if ((entry.pointsPassed > 0 || objective->points->count == 1) && left > 0)
    {
        MoodMessage mood;
        WorldMessage_Init(&mood, kObjMsgActorMoodReaction);
        mood.actsOut = 0;
        mood.mood = 2;
        SendTo(entity, &mood);
    }
    if (left == 0)
    {
        if (Common_util_821B4CD0())
        {
            if (PlayerRewind* const replay = ReplayEntry(Common_util_82261A88(), entity))
                banjoactor_util_824DC028(replay);
        }
        Group8221A350_823E5740(objective, entity, player, value, 1);
        if (objective->objects && objective->objectIndicator)
        {
            if (Entity* const object = PlayerObject(objective->objects, player))
                HudIndicators_Remove(objective->world->level->indicators.levelSet, player,
                                     reinterpret_cast<Object*>(object), nullptr);
        }
        return;
    }
    if (!Common_util_82206CB0(entity))
        return;
    if (Common_util_821B4CD0())
        Group8221A350_824DC9C0(Common_util_82261A88(), entity);
    bool more = false;
    if (left > 1)
    {
        if (objective->indicators && objective->pointIndicator)
        {
            const Vec4 next = PointPosition(PointAt(objective, entry.pointsPassed + 1));
            HudIndicators_Add(objective->world, objective->indicators, player, nullptr, &next, objective->pointIndicator, 1, 0,
                              nullptr, false);
        }
        more = true;
    }
    Group8221A350_823E4DC8(objective, world, player, value, more);
}

// 0x823E5C20. How far the player's entity has come from the last point passed toward the next, by distance.
void UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E5C20(Objective1* objective, Profile* player)
{
    Objective1Entry& entry = objective->players[Session_LookupPlayerValue(player)];
    entry.progress = 0.0f;
    const auto passed = static_cast<uint32_t>(entry.pointsPassed);
    if (!objective->points || objective->pointsToPass <= 0 || !passed || passed >= static_cast<uint32_t>(objective->pointsToPass))
        return;
    const auto count = static_cast<uint32_t>(objective->points->count);
    const Vec4 from = PointPosition(&objective->points->data[(passed - 1) % count]);
    const Vec4 to = PointPosition(&objective->points->data[passed % count]);
    Entity** const entities = objective->world->level->playerEntities;
    const Entity* const entity = entities ? entities[Session_LookupPlayerValue(player)] : nullptr;
    const Vec4 fromOffset = Minus(entity->position, from);
    const Vec4 toOffset = Minus(entity->position, to);
    const float fromDistance = std::sqrt(Dot3(fromOffset, fromOffset));
    const float toDistance = std::sqrt(Dot3(toOffset, toOffset));
    entry.progress = fromDistance / (toDistance + fromDistance);
}

// 0x823E58F0. The player's time is up: once every value's wasUpdated matches its isTimeUp the indicators go. For a
// local player the speed dial hides and, with resetsPoints, the points go back to state 0 and their objects are told.
void UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E58F0(Objective1* objective, Entity* entity,
                                                                       Profile* player)
{
    objective->players[Session_LookupPlayerValue(player)].isTimeUp = 1;
    bool all = true;
    for (const Objective1Entry& entry : objective->players)
        all = all && entry.wasUpdated == entry.isTimeUp;
    if (objective->indicators && all)
    {
        HudIndicators_DestroySet(&objective->world->level->indicators, objective->indicators);
        objective->indicators = nullptr;
    }
    if (!Common_util_82206CB0(entity))
        return;
    if (objective->usesSpeedGates)
        Group8255A5E0(player);
    if (!objective->points || !objective->resetsPoints)
        return;
    for (int32_t i = 0; i < objective->points->count; ++i)
    {
        ObjectivePoint* const point = &objective->points->data[i];
        Entity* const object = point->entity;
        if (!object)
            continue;
        FnTable82100A40_util_823D4D20(point, 0, player);
        SlotMessage hidden;
        WorldMessage_Init(&hidden, kObjMsgAvatarBeingHidden);
        hidden.slot = static_cast<int32_t>(Player_SlotFromController(player));
        SendTo(object, &hidden);
        EntityAvatarPitStop_util(object, static_cast<int32_t>(Player_SlotFromController(player)), 1);
    }
}

// 0x823E3BC0. Until the player's done, tests the next point (type 0 gates, type 1 regions); online a replay rewind
// puts the player back one. Once done, gives the result when the time left runs out.
int32_t UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_823E3BC0(Objective* base, int32_t, GameWorld* world,
                                                                  Entity* entity, Profile* player, float dt)
{
    auto* const objective = static_cast<Objective1*>(base);
    const uint32_t value = Session_LookupPlayerValue(player);
    FnTable82100A40_util_823E5A58(objective);
    Objective1Entry& entry = objective->players[value];
    entry.wasUpdated = 1;
    if (!(entry.timeLeft < 0.0f))
    {
        entry.timeLeft -= entry.holdsLevelTime ? WorldStep(objective->world) : dt;
        if (entry.timeLeft < 0.0f)
        {
            UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E58F0(objective, entity, player);
            return entry.result;
        }
        return 0;
    }
    if (!objective->points)
        return 0;

    bool rewind = false;
    if (Common_util_821B4CD0())
    {
        PlayerRewind* const replay = ReplayEntry(Common_util_82261A88(), entity);
        if (replay && replay->isActive && replay->isPlaying)
        {
            rewind = (replay->playedFlags & 1) != 0;
            replay->playedFlags &= ~1u;
        }
    }
    if (rewind)
    {
        if (entry.pointsPassed > 0)
        {
            --entry.pointsPassed;
            const Vec4 position = PointPosition(PointAt(objective, entry.pointsPassed));
            if (objective->indicators && objective->pointIndicator)
                HudIndicators_Add(objective->world, objective->indicators, player, nullptr, &position, objective->pointIndicator,
                                  1, 0, nullptr, false);
            UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E4BE8(objective, world, player, value);
            if (world)
                WorldHook4_util_823E7E90(objective->level, world, 0);
        }
        entry.lastPosition = entity->position;
    }
    else
    {
        ObjectivePoint* const point = PointAt(objective, entry.pointsPassed);
        int32_t result = 0;
        bool tested = true;
        if (point->keepsState == 0)
        {
            Array* const objects = objective->objects;
            if (objects && Common_util_82206CB0(entity) && objects->end != objects->begin)
            {
                Entity* const object = PlayerObject(objects, player);
                result =
                    UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E5080(objective, point, object, value,
                                                                                     false);
                if (object)
                {
                    const bool outside = UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper(entity, object) != 0;
                    if (HudIndicatorEntry* const mark =
                            Vehicle_util_821DB010(objective->world->level->indicators.levelSet, player,
                                                  reinterpret_cast<Object*>(object), nullptr))
                        mark->isHidden = !outside;
                }
            }
            else
            {
                result = UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E5080(
                    objective, point, entity, value, !Common_util_82206CB0(entity));
            }
        }
        else if (point->keepsState == 1)
        {
            result = entity ? UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E5460(objective, point,
                                                                                                entity, value)
                            : 1;
            if (!result)
                Group8221A350_823E5740(objective, entity, player, value, 2);
        }
        else
            tested = false;
        if (tested && result == 2)
        {
            if (Common_util_82206CB0(entity))
            {
                if (world)
                    WorldHook4_util_823E7E90(objective->level, world, 0);
                CheckpointMessage message;
                WorldMessage_Init(&message, kObjMsgBanjoChallengeCheckpointPassed);
                const int32_t laps = objective->laps - (objective->laps > 1 ? 1 : 0);
                message.elementId = point->elementId;
                message.lap = entry.pointsPassed / (objective->pointsToPass / laps) + 1;
                message.sender = objective;
                WorldMessages_Post(world, &message);
            }
            ++entry.pointsScored;
            Group8221A350_823E5DD8(objective, world, entity, player);
        }
    }

    UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E5C20(objective, player);
    if (g_loadedDlcCount <= 0)
        return 0;
    const AssetId* const game = &objective->level->gameId;
    bool chariots = Movie_SameAsset(&g_chariotsRaceChallengeId, game);
    if (!chariots)
    {
        const AssetId part2 = AssetId_FromName("aid_challenge_banjoxdlc_carpark_act1_game1part2", 0);
        chariots = Movie_SameAsset(&part2, game);
    }
    if (!chariots)
        return 0;
    if (Common_util_82206CB0(entity))
    {
        for (uint32_t i = 0; i < 8; ++i)
        {
            if (i != value && std::bit_cast<uint32_t>(objective->players[i].unk30))
            {
                Player_AwardAchievement(player, kAchievement52);
                break;
            }
        }
    }
    else if (const Entity* const ride = entity->ride; ride && !std::bit_cast<uint32_t>(entry.unk30))
        entry.unk30 = std::bit_cast<float>(ride->everHitByWeldarsBreath);
    return 0;
}

// 0x823E4220
void Unreferenced_823E4220(Objective* base)
{
    auto* const objective = static_cast<Objective1*>(base);
    ReleaseHolds(objective);
    ForLocalPlayers([&](Profile* player) {
        if (objective->usesSpeedGates)
            Group8255A5E0(player);
    });
    if (objective->points)
    {
        Mem_Free(objective->points);
        objective->points = nullptr;
    }
    if (objective->objects)
    {
        Mem_Free(objective->objects);
        objective->objects = nullptr;
    }
}

// 0x823E48B8. Online, the points passed and the way to the next, times scorePerPoint. Offline, with the start record's
// unk2BC the count of players further on, else the points scored times scorePerPoint.
int32_t Unreferenced_helper_823E48B8(Objective* base, Profile* player)
{
    auto* const objective = static_cast<Objective1*>(base);
    const uint32_t value = Session_LookupPlayerValue(player);
    const Objective1Entry& entry = objective->players[value];
    if (g_isOnline)
        return static_cast<int32_t>((static_cast<float>(entry.pointsPassed) + entry.progress) *
                                    static_cast<float>(objective->scorePerPoint));
    if (player->isAI)
        return 0;
    const Record* const start = StartRecord(objective->level);
    if (!Word(start, 0x2BC))
        return static_cast<int32_t>(static_cast<float>(entry.pointsScored) * static_cast<float>(objective->scorePerPoint));
    const float mine = static_cast<float>(entry.pointsPassed) + entry.progress;
    int32_t ahead = 0;
    for (uint32_t i = 0; i < objective->level->sessionPlayerCount; ++i)
    {
        const Objective1Entry& other = objective->players[i];
        if (i != value && static_cast<float>(other.pointsPassed) + other.progress > mine)
            ++ahead;
    }
    return ahead;
}

// 0x823E4A68
void Unreferenced_823E4A68(Objective* base, Profile* player, int32_t* out)
{
    const int32_t team = Team(base, player);
    out[team] = Unreferenced_helper_823E48B8(base, player);
}

// 0x823E42D0. Shows the first points, the local players' first two indicators and their objects' marks. With one
// player the rider in its ride takes the path; with more each player's entity does.
void Unreferenced_823E42D0(Objective* base)
{
    auto* const objective = static_cast<Objective1*>(base);
    if (objective->indicators)
        objective->indicators->mode = 2;
    objective->wasStarted = 1;
    if (objective->points && objective->hidesUntilStart)
    {
        const int32_t shown = std::min(objective->points->count, 3);
        for (int32_t i = 0; i < shown; ++i)
        {
            if (Entity* const object = objective->points->data[i].entity)
                avatar_Show(object, objective->world);
        }
    }
    ForLocalPlayers([&](Profile* player) {
        if (Objective1Points* const points = objective->points)
        {
            ObjectivePoint* const first = &points->data[0];
            if (objective->usesSpeedGates)
            {
                const float speed = first->minSpeed;
                if (MapScene* const scene = Common_util_822289D8(g_app->layoutStack, player))
                    FnTable82100A40_util(scene, speed);
            }
            FnTable82100A40_util_823D4D20(first, 4, player);
            if (objective->pointsToPass > 2)
                FnTable82100A40_util_823D4D20(&points->data[1], 1, player);
            if (objective->indicators && objective->pointIndicator)
            {
                for (int32_t i = 0; i < points->count && i < 2; ++i)
                {
                    const Vec4 position = PointPosition(&points->data[i]);
                    HudIndicators_Add(objective->world, objective->indicators, player, nullptr, &position,
                                      objective->pointIndicator, 1, 0, nullptr, false);
                }
            }
        }
        if (objective->objects && objective->objectIndicator)
            HudIndicators_Add(objective->world, objective->world->level->indicators.levelSet, player,
                              reinterpret_cast<Object*>(PlayerObject(objective->objects, player)), nullptr,
                              objective->objectIndicator, 1, 0, nullptr, false);
    });

    WorldLevel* const level = objective->level;
    if (level->sessionPlayerCount > 1)
    {
        for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
        {
            Entity* const entity =
                level->playerEntities ? level->playerEntities[Session_LookupPlayerValue(g_session.players[i])] : nullptr;
            Common_util_8227E2C0(entity->mind, objective->path);
            // The Xbox sets it without checking there's a path.
            if (WorldPathFollower* const block = entity->mind->pathFollower)
                block->isRanked = 1;
        }
        return;
    }
    if (!objective->path)
        return;
    Entity** const entities = objective->world->level->playerEntities;
    Entity* const entity = entities ? entities[Session_LookupPlayerValue(g_session.players[0])] : nullptr;
    if (!(entity->body->flags->flags56 & 4) || !entity->ride)
        return;
    const Entity* const ride = entity->ride;
    const Entity_1220* part = ride->parts;
    while (part < ride->partsEnd && part->kind != 2)
        ++part;
    const Entity_C40* const seat = part < ride->partsEnd ? part->block : nullptr;
    Entity* const rider = seat ? seat->firstRider : nullptr;
    if (rider && rider != entity)
    {
        Common_util_8227E2C0(rider->mind, objective->path);
        entity->body->flags->flags88 |= 0x40;
    }
}

// 0x823E46A0
void Unreferenced_823E46A0(Objective* base)
{
    auto* const objective = static_cast<Objective1*>(base);
    ReleaseHolds(objective);
    ForLocalPlayers([&](Profile* player) {
        if (objective->usesSpeedGates)
            Group8255A5E0(player);
        if (!objective->objects || !objective->objectIndicator)
            return;
        for (Entity** it = Begin<Entity>(objective->objects); it < End<Entity>(objective->objects); ++it)
            HudIndicators_Remove(objective->world->level->indicators.levelSet, player, reinterpret_cast<Object*>(*it),
                                 nullptr);
    });
}

// 0x823E5B60. A removed object leaves objects, and the local players' marks for it go.
void UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E5B60(Objective1* objective, void* object)
{
    Array* const objects = objective->objects;
    if (!objects)
        return;
    for (Entity** it = Begin<Entity>(objects); it < End<Entity>(objects); ++it)
    {
        if (*it != object)
            continue;
        ForLocalPlayers([&](Profile* player) {
            HudIndicators_Remove(objective->world->level->indicators.levelSet, player, static_cast<Object*>(object),
                                 nullptr);
        });
        Array_RemoveElement(objects, it);
        return;
    }
}

// 0x823E4778. In the carpark's fourth game another objective's point passed moves the first player on too, unless
// the start record's unk2BC is set.
void UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_823E4778(Objective* base, const WorldMessage* message)
{
    auto* const objective = static_cast<Objective1*>(base);
    if (message->type == kObjMsgSceneAvatarRemoved)
    {
        UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_helper_823E5B60(
            objective, static_cast<const WorldMessageObject*>(message)->object);
        return;
    }
    if (message->type != kObjMsgBanjoChallengeCheckpointPassed || !objective->isSetUp)
        return;
    const AssetId* const game = &objective->level->gameId;
    const AssetId part1 = AssetId_FromName("aid_challenge_banjoxdlc_carpark_act1_game4part1", 0);
    const AssetId part2 = AssetId_FromName("aid_challenge_banjoxdlc_carpark_act1_game4part2", 0);
    if (!Movie_SameAsset(&part1, game) && !Movie_SameAsset(&part2, game))
        return;
    if (static_cast<const CheckpointMessage*>(message)->sender == objective)
        return;
    if (Word(StartRecord(objective->level), 0x2BC))
        return;
    Profile* const player = g_session.players[0];
    Entity* const entity = !player || player->isAI || static_cast<uint32_t>(player->padIndex) >= 4
                               ? nullptr
                               : objective->world->players[player->padIndex].entity;
    Group8221A350_823E5DD8(objective, objective->world, entity, player);
}
} // namespace

// Slots: init, update, free, score, pair, event, start, stop, message, size. The size is the native struct's; the
// Xbox's sizes run from 0x90 to 0x2C0.
const ObjectiveKind kObjectiveKinds[41] = { // 0x821031B8
    {Nothing, DataRef_821031BC, DataRef_821031C0, DataRef_821031C4, DataRef_821031C8, NothingEvent, DataRef_821031D0,
     DataRef_821031D4, DataRef_821031D8, sizeof(Objective0)},
    {Nothing, UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_823E3BC0, Unreferenced_823E4220,
     Unreferenced_helper_823E48B8, Unreferenced_823E4A68, NothingEvent, Unreferenced_823E42D0, Unreferenced_823E46A0,
     UsesStr_aid_challenge_banjoxdlc_carpark_act1_gam_823E4778, sizeof(Objective1)},
    {Nothing, Unreferenced_823D8FB8, Unreferenced_823D90D8, Unreferenced_823D91E8, Unreferenced_823D9230, NothingEvent,
     Unreferenced_823D9138, Unreferenced_823D91C8, NothingMessage, sizeof(Objective2)},
    {Nothing, Unreferenced_823DDCC0, Unreferenced_823DE330, Unreferenced_helper_823DE888, Unreferenced_823DE8D0,
     NothingEvent, Unreferenced_823DE4B8, Unreferenced_823DE738, Unreferenced_823DE870, sizeof(Objective3)},
    {InlineArray_Init_thunk_823D9490, Unreferenced_823D94A8, Unreferenced_823D9B08, Unreferenced_823DA178,
     Unreferenced_823DA1B8, NothingEvent, Unreferenced_823D9BF0, Unreferenced_823D9EA8, Unreferenced_823D9EC8,
     sizeof(Objective4)},
    {Nothing, Unreferenced_823DC628, Nothing, Unreferenced_823DC730, Unreferenced_823DC778, NothingEvent, Nothing,
     Nothing, NothingMessage, sizeof(Objective5)},
    {Nothing, Unreferenced_823DCCC0, Mem_Free_wrapper_823E0908, Object_GetField94<Objective6>,
     Unreferenced_823E0A60<Objective6>, NothingEvent, Unreferenced_823DCD20, Nothing, Unreferenced_823DCDE8,
     sizeof(Objective6)},
    {Nothing, Unreferenced_823E7900, Unreferenced_823E7A00, Unreferenced_823E7B78, Unreferenced_823E7B90, NothingEvent,
     Unreferenced_823E7A38, Nothing, Unreferenced_823E7AD8, sizeof(Objective7)},
    {Nothing, Unreferenced_823E3280, Mem_Free_wrapper_823E0908, Unreferenced_823E3448, Unreferenced_823E3458,
     NothingEvent, Unreferenced_823E33A8, Nothing, NothingMessage, sizeof(Objective8)},
    {Nothing, Unreferenced_823E0620, Mem_Free_wrapper_823E0908, Object_GetField94<Objective9>,
     Unreferenced_823E0A60<Objective9>, NothingEvent, Unreferenced_823E0948, Nothing, Unreferenced_823E09F0,
     sizeof(Objective9)},
    {Nothing, Unreferenced_823E7D28, Nothing, Unreferenced_823E7E30, Unreferenced_823E7E40, NothingEvent, Nothing,
     Nothing, NothingMessage, sizeof(Objective10)},
    {Nothing, Unreferenced_823DC7E0, Unreferenced_823DC9F8, Get32_9C, Unreferenced_823DCBC8, NothingEvent,
     Unreferenced_823DCA98, Unreferenced_823DC9F8, Unreferenced_823DCBA8, sizeof(Objective11)},
    {Nothing, Unreferenced_823E6FA8, Unreferenced_823E71B0, ScoreNone, Unreferenced_823E72C8, NothingEvent, Nothing,
     Nothing, NothingMessage, sizeof(Objective12)},
    {Nothing, Unreferenced_823E7200, Nothing, ScoreNone, Unreferenced_823E72C8, NothingEvent, Nothing, Nothing,
     NothingMessage, sizeof(Objective13)},
    {Nothing, Unreferenced_823DF898, Mem_Free_wrapper_823E0908, ScoreNone, Unreferenced_823E72C8, NothingEvent,
     Nothing, Nothing, Unreferenced_823E09F0, sizeof(Objective14)},
    {Nothing, Unreferenced_823E0FC0, Unreferenced_823E1168, ScoreNone, Unreferenced_823E72C8, NothingEvent, Nothing,
     Unreferenced_823E1168, NothingMessage, sizeof(Objective15)},
    {Nothing, Unreferenced_823D8D88, Unreferenced_823D8DA0, ScoreNone, Unreferenced_823E72C8, NothingEvent,
     Unreferenced_823D8E40, Nothing, NothingMessage, sizeof(Objective16)},
    {Nothing, Unreferenced_823E7320, Nothing, ScoreNone, Unreferenced_823E72C8, NothingEvent, Nothing, Nothing,
     NothingMessage, sizeof(Objective17)},
    {Nothing, Unreferenced_823D8ED8, Nothing, ScoreNone, Unreferenced_823E72C8, NothingEvent, Nothing, Nothing,
     NothingMessage, sizeof(Objective18)},
    {Nothing, Unreferenced_823DF128, Nothing, ScoreNone, Unreferenced_823E72C8, NothingEvent, Nothing, Nothing,
     NothingMessage, sizeof(Objective19)},
    {Nothing, Unreferenced_823E7728, Nothing, ScoreNone, Unreferenced_823E72C8, NothingEvent, Unreferenced_823E7820,
     Nothing, NothingMessage, sizeof(Objective20)},
    {Nothing, Unreferenced_823E34A8, Unreferenced_823E3858, ScoreNone, Unreferenced_823E3998, NothingEvent,
     Unreferenced_823E38C8, Nothing, Unreferenced_823E3968, sizeof(Objective21)},
    {Nothing, Unreferenced_823E6228, Unreferenced_823E6408, ScoreNone, Unreferenced_823E72C8, NothingEvent,
     Unreferenced_823E6300, Unreferenced_823E6408, NothingMessage, sizeof(Objective22)},
    {Nothing, Unreferenced_823E73D8, DataRef_821031D4, ScoreNone, Unreferenced_823E72C8, NothingEvent, Nothing,
     Unreferenced_823E7590, Unreferenced_823E75B8, sizeof(Objective23)},
    {Nothing, UsesStr_fxEffectMPVehicleGainingPoints, Unreferenced_823E1B60, Unreferenced_823E1B90,
     Unreferenced_823E1BD0, Unreferenced_823E1C28, Unreferenced_823E19C0, Unreferenced_823E1B60, Unreferenced_823E1B68,
     sizeof(Objective24)},
    {Nothing, Unreferenced_823D93E0, Nothing, ScoreNone, Unreferenced_823E72C8, NothingEvent, Nothing, Nothing,
     NothingMessage, sizeof(Objective25)},
    {Nothing, Unreferenced_823DC008, Unreferenced_823DC228, Unreferenced_823DC3B0, Unreferenced_823DC3F0, NothingEvent,
     Nothing, Nothing, Unreferenced_823DC2A8, sizeof(Objective26)},
    {Nothing, UpdateDone, Nothing, ScoreNone, Unreferenced_823E72C8, NothingEvent, Unreferenced_823E0C28, Nothing,
     NothingMessage, sizeof(Objective27)},
    {InlineArray_Init_thunk_823DD120, Unreferenced_823DD138, InlineArray_Free_thunk_823E0218<Objective28>,
     Unreferenced_823DD7D8, Unreferenced_823DD818, NothingEvent, Unreferenced_823DD288, Unreferenced_823DD360,
     UsesStr_banjobrawl_suicide, sizeof(Objective28)},
    {Nothing, Unreferenced_823E0C40, Unreferenced_823E0DD0, ScoreNone, Unreferenced_823E72C8, NothingEvent, Nothing,
     Nothing, Unreferenced_823E0E10, sizeof(Objective29)},
    {Nothing, Unreferenced_823E64F0, Unreferenced_823E6DA8, Get32_90<Objective30>, Unreferenced_823E6F60<Objective30>,
     NothingEvent, Nothing, Unreferenced_823E6E40, Unreferenced_823E6EC8, sizeof(Objective30)},
    {Nothing, UpdateNever, Unreferenced_823D8EF0, ScoreNone, Unreferenced_823E72C8, NothingEvent,
     Unreferenced_823D8F40, Nothing, NothingMessage, sizeof(Objective31)},
    {Nothing, Unreferenced_823DFCD0, Unreferenced_823DFF00, ScoreNone, Unreferenced_823E0080, NothingEvent,
     Unreferenced_823DFF70, Unreferenced_823DFFE8, NothingMessage, sizeof(Objective32)},
    {Nothing, Unreferenced_823DFA98, Unreferenced_823DFBD8, ScoreNone, Unreferenced_823DFC78, NothingEvent,
     Unreferenced_823DFBE0, Nothing, Unreferenced_823DFC18, sizeof(Objective33)},
    {InlineArray_Init_thunk_823E00D8, Unreferenced_823E00F0, InlineArray_Free_thunk_823E0218<Objective34>, ScoreNone,
     Unreferenced_823DFC78, NothingEvent, UsesStr_dialog_ingame_playerscoredgoal_d_d, Unreferenced_823E0528,
     Unreferenced_823E05D0, sizeof(Objective34)},
    {Nothing, Unreferenced_823DF930, Nothing, Unreferenced_823DFA00, Unreferenced_823DFA40, NothingEvent, Nothing,
     Nothing, NothingMessage, sizeof(Objective35)},
    {Nothing, UpdateNever, Unreferenced_823D8F88, ScoreNone, Unreferenced_823E72C8, NothingEvent,
     Unreferenced_823D8FA0, Nothing, NothingMessage, sizeof(Objective36)},
    {Nothing, Unreferenced_823E11E0, Mem_Free_wrapper_823E0908, Get32_90<Objective37>,
     Unreferenced_823E6F60<Objective37>, NothingEvent, Unreferenced_823E1280, Unreferenced_823E1368,
     Unreferenced_823E1388, sizeof(Objective37)},
    {Nothing, Unreferenced_823E0AA8, Nothing, ScoreNone, NothingPair, NothingEvent, Nothing, Unreferenced_823E0BE0,
     NothingMessage, sizeof(Objective38)},
    {Nothing, Unreferenced_823E3160, Nothing, ScoreNone, NothingPair, NothingEvent, Unreferenced_823E3240, Nothing,
     NothingMessage, sizeof(Objective39)},
    {Nothing, Unreferenced_823E60E0, Nothing, ScoreNone, NothingPair, NothingEvent, Nothing, Nothing, NothingMessage,
     sizeof(Objective40)},
};

// 0x825F66B0
Entity* Vehicle_util_825F66B0(const Entity* ride, const Entity* after, int32_t kind)
{
    bool next = after == nullptr;
    for (const Entity_1220* part = ride->parts; part < ride->partsEnd; ++part)
    {
        if (kind != 1 && part->kind != kind)
            continue;
        Entity* const rider = part->block->firstRider;
        if (next)
            return rider;
        next = after == rider;
    }
    return nullptr;
}

// 0x825F6540. A new rider in a group whose world entry is flagged takes the vehicle into that group too; the Xbox
// reads address 0xC when the group has no entry.
void banjoactorNetObjVDTStateDriveVehicle_util_825F6540(Entity* vehicle, Entity* entity, int32_t kind,
                                                        const Entity_C40* seat, uint8_t unk2)
{
    for (auto* rider = InlineArray_Begin<Entity_1234>(vehicle->riders);
         rider < InlineArray_End<Entity_1234>(vehicle->riders); ++rider)
    {
        if (rider->rider == entity)
            rider->seat = seat;
        else if (seat && rider->seat == seat)
            rider->rider = entity;
        else
            continue;
        rider->blockKind = kind;
        rider->unk0C = unk2;
        return;
    }
    auto* const added = static_cast<Entity_1234*>(InlineArray_Push(&vehicle->riders));
    added->rider = entity;
    added->blockKind = kind;
    added->seat = seat;
    added->unk0C = unk2;
    EnclosedArea* const group = entity->area;
    if (!group)
        return;
    const InlineArray& entries = reinterpret_cast<const GameWorld*>(entity->world)->enclosedAreaSurfaces;
    const EnclosedAreaSurface* entry = InlineArray_Begin<EnclosedAreaSurface>(entries);
    while (entry < InlineArray_End<EnclosedAreaSurface>(entries) && entry->surfaceKind != group->surfaceKind)
        ++entry;
    if (entry == InlineArray_End<EnclosedAreaSurface>(entries))
        return;
    if (entry->hasWater && vehicle->area != group)
        vehicleBlockSpecospy_util(group, vehicle);
}
