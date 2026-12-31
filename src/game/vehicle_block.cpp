#include "game/vehicle_block.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

#include "core/array.h"
#include "core/caff.h"
#include "core/memory.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/math.h"
#include "core/inline_array.h"
#include "game/actuator.h"
#include "game/animation.h"
#include "game/asset_handlers.h"
#include "game/avatar_callouts.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/named_assets.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/replay_events.h"
#include "game/replay_recorder.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_net_object.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"
#include "libraries/havok.h"

namespace
{
// Records the block's event with the current level script while it records the block.
template <typename Event>
void RecordBlockEvent(VehicleBlock* block, int32_t type, Event event)
{
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    if (const ScriptHandle* const entry = ScriptHandles_Find(&script->handles, block, 0))
    {
        event.id = entry->id;
        script->recorder->RecordEvent(script, type, &event);
    }
}

struct BlockValueEvent
{
    uint32_t id;
    int32_t value; // 0x04
};

struct BlockModelValueEvent
{
    uint32_t id;
    uint8_t index; // 0x04
    uint8_t value; // 0x05
    uint8_t unused[2];
};

struct BlockAnimEvent
{
    uint32_t id;
    int32_t state;   // 0x04
    float time;      // 0x08
    float speed;     // 0x0C
    int32_t stopped; // 0x10
    int32_t setTime; // 0x14
};

// Deletes the anim player when the block owns it, and drops the animation.
void StopAnim(VehicleBlock* block)
{
    if (!block->animPlayer)
        return;
    if (block->ownsAnimPlayer)
    {
        delete block->animPlayer;
        block->animPlayer = nullptr;
    }
    block->animation = nullptr;
}
} // namespace

// 0x821C95F8
void vehicleBlock_SetAnimMode(VehicleBlock* block, int32_t value)
{
    constexpr int32_t kEvent = 37;
    block->animMode = value;
    RecordBlockEvent(block, kEvent, BlockValueEvent{0, value});
}

// 0x82600600. Plays the animation on the block's anim player, made the first time, faded in over 0.25 unless the
// player is new or noFade is set; then holds the entry's asset in place of the last one.
void vehicleBlock_PlayAnimation(VehicleBlock* block, const AssetId* anim, const AssetId* asset, int32_t isRunning,
                          float time, float speed, int32_t noFade)
{
    constexpr float kFade = 0.25f; // flt_82108AAC
    constexpr int32_t kPlayFlags = 0x12;
    float fade = 0.0f;
    if (!block->animPlayer && block->model)
        block->animPlayer = AnimPlayer_Create(block->model);
    else if (!noFade)
        fade = kFade;
    AnimRef ref;
    AnimRef_Init(&ref, anim);
    block->animation = Animation_Create(&ref, time, speed, static_cast<uint32_t>(isRunning));
    AnimPlayer_Play(block->animPlayer, block->animation, fade, kPlayFlags);
    if (!block->keepsAnimAsset && block->animAsset)
        Asset_Release(block->animAsset);
    block->animAsset = nullptr;
    if (*asset)
        block->animAsset = Asset_Get(asset, 1);
}

// 0x826004A0. Plays the state's animation, or with the same state playing sets its time and speed; false, stopping
// the animation, when the state has none.
bool vehicleBlock_PlayAnimStateWithSpeed(VehicleBlock* block, int32_t state, float time, float speed,
                                      int32_t stopped, int32_t setTime, int32_t held)
{
    if (!block->stateAnimations[state].animation)
    {
        StopAnim(block);
        return false;
    }
    const int32_t notStopped = stopped == 0;
    if (block->animPlayer && block->animState == state && block->animation)
    {
        if (setTime)
            AnimClipNode_SetTime(block->animation, time, false);
        AnimClipNode_SetSpeed(block->animation, speed);
        AnimClip_SetWrapMode(&block->animation->clip, notStopped);
        block->holdsAnimState = held;
    }
    else
    {
        if (!block->animPlayer && block->model)
            block->animPlayer = AnimPlayer_Create(block->model);
        block->animState = state;
        block->holdsAnimState = held;
        vehicleBlock_PlayAnimation(block, &block->stateAnimations[state].animation, &block->stateAnimations[state].heldAsset, notStopped, time,
                             speed, 0);
    }
    vehicleBlock_RecordAnimState(block, state, time, speed, stopped, setTime);
    return true;
}

// 0x82529C48
void vehicleBlock_RecordAnimState(VehicleBlock* block, int32_t state, float time, float speed,
                                    int32_t stopped, int32_t setTime)
{
    constexpr int32_t kEvent = 36;
    RecordBlockEvent(block, kEvent, BlockAnimEvent{0, state, time, speed, stopped, setTime});
}

// 0x8260FBC8. Drops the block's script handles and replay objects, then destroys and frees it.
void vehicleBlock_UnregisterAndFree(VehicleBlock* block)
{
    LevelScript_ReleaseBlock(block);
    LevelScript* const script = Level_CurrentScript();
    if (script && script->isReplay)
        ReplayObjects_DestroyForObject(script, block);
    Object_DestroyAndFree(block);
}

// 0x8260FC20. The entry's fired word sits at 0x3C4 in 12-byte steps; the Xbox reads it without checking the block.
void vehicleBlock_FireEntry(VehicleBlock* block, Entity* vehicle, int32_t index)
{
    LevelScript* const script = Level_CurrentScript();
    if (script && script->isRecording && !script->isReplay && block && block->model)
    {
        ModelInstance* const model = block->model;
        if (const ScriptHandle* const entry = ScriptHandles_Find(&script->handles, block, 0))
        {
            for (int32_t i = 0; i < ModelInstance_GetBoneCount(reinterpret_cast<void**>(model)); ++i)
            {
                void* const key = reinterpret_cast<void*>(static_cast<uintptr_t>((entry->id << 8) + i));
                if (ScriptHandle* const bone = ScriptHandles_Find(&script->handles, key, 1))
                    ScriptHandleKind_SendCurrentTransform(bone->kindId, script, bone, false);
            }
        }
    }
    uint32_t& fired = block->buttonEntries[index].isFired;
    if (fired)
        return;
    reinterpret_cast<VehicleBlockClass*>(block)->Fire(vehicle, index);
    if (MultiplayerObject* const net = reinterpret_cast<Object*>(block)->netObject)
        static_cast<VehicleBlockNetObject*>(net)->SignalFire();
    fired = 1;
}

// 0x8260FD50
void vehicleBlock_StopFireEntry(VehicleBlock* block, Entity* vehicle, int32_t index)
{
    uint32_t& fired = block->buttonEntries[index].isFired;
    if (!fired)
        return;
    reinterpret_cast<VehicleBlockClass*>(block)->StopFire(vehicle, index);
    if (MultiplayerObject* const net = reinterpret_cast<Object*>(block)->netObject)
        static_cast<VehicleBlockNetObject*>(net)->SignalStopFire();
    fired = 0;
}

// 0x8260FDC8. Sets the 4-bit model value, recording a change.
void vehicleBlock_SetModelValue(VehicleBlock* block, uint8_t index, uint8_t value)
{
    constexpr int32_t kEvent = 34;
    ModelInstance* const model = block->model;
    const uint8_t current = model ? (model->objectValues.firstSlotValues[index >> 1] >> ((index & 1) * 4)) & 0xF : 0;
    if (current != value)
        RecordBlockEvent(block, kEvent, BlockModelValueEvent{0, index, value, {}});
    if (block->model)
        ModelObjectValues_Set(&block->model->objectValues, index, value);
}

namespace
{
// The lights of the block's model, or null without a model or a light chunk.
const ModelLights* BlockLights(const VehicleBlock* block)
{
    const ModelAsset* const model = block->model->asset;
    if (!model)
        return nullptr;
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->parts));
    return static_cast<const ModelLights*>(chunks->chunks[kModelLightSlot]);
}

Vec4 MaxVec(const Vec4& a, const Vec4& b)
{
    return Vec4{std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z), std::max(a.w, b.w)};
}
} // namespace

// 0x825EE4A8. Adds the block's model lights to the vehicle's spotlights, placed by the block's rotation and
// localTransform, until there are 8; a block already in the list adds none.
Entity* Vehicle_AddBlockSpotlights(Entity* vehicle, VehicleBlock* block)
{
    constexpr int32_t kMaxLights = 8;
    constexpr float kBrighten = 1.2f; // flt_8210389C
    if (vehicle->spotlightCount >= kMaxLights)
        return vehicle;
    const ModelLights* const lights = BlockLights(block);
    if (!lights || lights->lightCount <= 0)
        return vehicle;
    for (int32_t i = 0; i < vehicle->spotlightCount; ++i)
    {
        if (vehicle->spotlights[i].block == block)
            return vehicle;
    }
    Matrix44 transform = Matrix44_RotationQuaternion(kBlockTurns[block->turn]);
    transform.r[3] = Vec4{block->localTransform.r[3].x, block->localTransform.r[3].y, block->localTransform.r[3].z, 1.0f};
    float unpacked[4];
    Color_UnpackArgb(block->colour, unpacked);
    const Vec4 color{unpacked[0] * kBrighten, unpacked[1] * kBrighten, unpacked[2] * kBrighten,
                     unpacked[3] * kBrighten};
    const auto* const records = reinterpret_cast<const ModelLight*>(Caff_Pointer(lights->lights));
    for (int32_t i = 0; i < lights->lightCount && vehicle->spotlightCount < kMaxLights; ++i)
    {
        const ModelLight& record = records[i];
        VehicleSpotlight& entry = vehicle->spotlights[vehicle->spotlightCount++];
        entry.block = block;
        entry.innerRadius = record.innerRadius;
        entry.radius = record.radius;
        entry.coneAngle = record.coneAngle;
        entry.colour = color;
        const Matrix44& m = transform;
        const float x = record.position[0], y = record.position[1], z = record.position[2];
        entry.position = Vec4{x * m.r[0].x + y * m.r[1].x + z * m.r[2].x + m.r[3].x,
                           x * m.r[0].y + y * m.r[1].y + z * m.r[2].y + m.r[3].y,
                           x * m.r[0].z + y * m.r[1].z + z * m.r[2].z + m.r[3].z,
                           x * m.r[0].w + y * m.r[1].w + z * m.r[2].w + m.r[3].w};
        entry.direction = Vec4{record.direction[0], record.direction[1], record.direction[2], 0.0f};
        vehicle->spotlightsChanged = 1;
    }
    return vehicle;
}

// 0x825EE7C8. Drops the block's spotlights, moving the last one into each gap; the last one gone takes the light
// out of its world.
void Vehicle_RemoveBlockSpotlights(Entity* vehicle, VehicleBlock* block)
{
    if (vehicle->spotlightCount <= 0)
        return;
    const ModelLights* const lights = BlockLights(block);
    if (!lights || lights->lightCount <= 0)
        return;
    int32_t i = 0;
    while (i < vehicle->spotlightCount)
    {
        if (vehicle->spotlights[i].block != block)
        {
            ++i;
            continue;
        }
        if (--vehicle->spotlightCount > 0)
        {
            vehicle->spotlights[i] = vehicle->spotlights[vehicle->spotlightCount];
            vehicle->spotlightsChanged = 1;
        }
        else if (vehicle->spotlight != -1)
        {
            if (vehicle->spotlightWorld)
                FxGravityGun_RemoveEntry(vehicle->spotlightWorld->environment, vehicle->spotlight);
            vehicle->spotlight = -1;
            vehicle->spotlightWorld = nullptr;
        }
    }
}

// 0x825EE8B8. Replaces the vehicle's light in the world with one for all its spotlights: their average position and
// largest colour and sizes. Only a single spotlight keeps its cone, else the light points along z without one.
void Vehicle_RebuildSpotlight(Entity* vehicle, GameWorld* world)
{
    constexpr Vec4 kAlongZ{0.0f, 0.0f, 1.0f, 0.0f}; // v71
    if (vehicle->spotlight != -1)
    {
        if (vehicle->spotlightWorld)
            FxGravityGun_RemoveEntry(vehicle->spotlightWorld->environment, vehicle->spotlight);
        vehicle->spotlightWorld = nullptr;
        vehicle->spotlight = -1;
    }
    const int32_t count = vehicle->spotlightCount;
    if (count <= 0)
        return;
    const VehicleSpotlight* const entries = vehicle->spotlights;
    float brightness = entries[0].innerRadius;
    float radius = entries[0].radius;
    float cone = entries[0].coneAngle;
    Vec4 color = entries[0].colour;
    Vec4 sum = entries[0].position;
    Vec4 direction = entries[0].direction;
    if (count > 1)
    {
        cone = 0.0f;
        direction = kAlongZ;
        for (int32_t i = 1; i < count; ++i)
        {
            color = MaxVec(color, entries[i].colour);
            sum = Vec4{sum.x + entries[i].position.x, sum.y + entries[i].position.y, sum.z + entries[i].position.z,
                       sum.w + entries[i].position.w};
            brightness = brightness - entries[i].innerRadius >= 0.0f ? brightness : entries[i].innerRadius;
            radius = radius - entries[i].radius >= 0.0f ? radius : entries[i].radius;
        }
    }
    WorldEnvironment* const environment = world->environment;
    const float scale = 1.0f / static_cast<float>(count);
    const Vec4 position{sum.x * scale, sum.y * scale, sum.z * scale, sum.w * scale};
    const int32_t handle = FxGravityGun_AddEntry(environment, &position, &color, brightness, radius, 0);
    if (handle != -1 && cone > 0.0f)
    {
        const float cosine = Math_PolynomialCos(cone);
        WorldEnvironmentLight& light = environment->lights[environment->lightOfHandle[handle]];
        light.coneCosine = cosine;
        light.direction = direction;
        light.localDirection = direction;
        light.hasChanged = 1;
    }
    vehicle->spotlightWorld = world;
    vehicle->spotlight = handle;
    vehicle->spotlightsChanged = 0;
}

// 0x825ED3E0. Marks the vehicle's missingBlocks entry at the position, then has the block's class add it; once added,
// counts it and records where it sits while the current level script records.
int32_t Vehicle_AddBlock(Entity* vehicle, VehicleBlock* block, uint32_t position,
                                      int32_t rotation, uint32_t* shift)
{
    for (VehicleMissingBlock* it = InlineArray_Begin<VehicleMissingBlock>(vehicle->missingBlocks);
         it < InlineArray_End<VehicleMissingBlock>(vehicle->missingBlocks); ++it)
    {
        if (it->cell == position)
        {
            it->isFilled = 1;
            break;
        }
    }
    const int32_t added = reinterpret_cast<VehicleBlockClass*>(block)->AttachToVehicle(vehicle, position, rotation, shift, 1);
    if (!added)
        return added;
    Vehicle_GiveBlockButtons(vehicle, block);
    if (block->flags & 0x40)
        ++vehicle->noEditBlockCount;
    LevelScript* const script = Level_CurrentScript();
    if (script && script->isRecording && !script->isReplay && vehicle->world)
        LevelScript_RecordBlockPlacement(script, block, true, false);
    return added;
}

// 0x825ED4E0
Entity* Vehicle_SplitOffBlock(Entity* vehicle, VehicleBlock* block, uint32_t* origin,
                                      uint32_t* offset, int32_t groups, bool usesBody, bool rebuild,
                                      GameWorld* world)
{
    Array* blocks = Array_Create(sizeof(VehicleBlock*), 1);
    *static_cast<VehicleBlock**>(Array_Push(&blocks)) = block;
    Entity* const split = Vehicle_SplitOffBlocks(vehicle, blocks, origin, offset, groups, usesBody, rebuild, false, world);
    Mem_Free(blocks);
    return split;
}

// 0x82617388. 2 with firstPoint and isDriverSeat set; with firstPoint and flag 1, 16 or 4 by flag 0x800;
// else 8 with firstPoint, or 1.
int32_t Seat_GetRole(const VehicleSeat* seat)
{
    if (seat->firstPoint && seat->isDriverSeat)
        return 2;
    if (seat->firstPoint && (seat->flags & 1))
        return (seat->flags & 0x800) ? 16 : 4;
    return seat->firstPoint ? 8 : 1;
}

namespace
{
struct OccupiedBlockDetachingMessage : WorldMessage // objMsgId_Banjo_Actor_OccupiedBlockDetaching, 12 on the Xbox
{
    Entity* vehicle;     // 0x04
    VehicleBlock* block; // 0x08
};
struct VehicleBreakUpMessage : WorldMessage // objMsgId_Banjo_Scene_Vehicle_BreakUp, 24 bytes on the Xbox
{
    Entity* vehicle; // 0x04
    uint32_t origin; // 0x08, how far the vehicle's blocks moved
    Entity* split;   // 0x0C
    uint32_t offset; // 0x10, the split vehicle's packed cell on the vehicle
    int32_t groups;  // 0x14
};
struct BeingEditedChangeMessage : WorldMessage // objMsgId_Banjo_VehicleBlock_BeingEditedChange, 8 on the Xbox
{
    int32_t isEdited; // 0x04
};
struct BlockLeftEvent
{
    uint32_t vehicle; // the vehicle's handle id
    uint32_t block;   // 0x04, the block's
};

void SendMessage(void* object, void* message)
{
    reinterpret_cast<WorldActorObject*>(object)->HandleMessage(message);
}

// Each block of an Array of block pointers, stepping by its element size.
template <typename Fn>
void ForEachBlock(const Array* blocks, Fn fn)
{
    for (const uint8_t* it = blocks->begin; it < blocks->end; it += blocks->elementSize)
        fn(*reinterpret_cast<VehicleBlock* const*>(it));
}

bool HoldsBlock(const Array* blocks, const VehicleBlock* block)
{
    for (const uint8_t* it = blocks->begin; it < blocks->end; it += blocks->elementSize)
    {
        if (*reinterpret_cast<VehicleBlock* const*>(it) == block)
            return true;
    }
    return false;
}

Vec4 Cross(const Vec4& a, const Vec4& b)
{
    return Vec4{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 0.0f};
}

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

// One less or one more join on the point, setting its model value to whether it has none left.
void StepJoins(VehicleBlock* block, VehicleBlockPoint* point, int32_t step)
{
    point->joinCount += step;
    if (point->modelValue != -1)
        vehicleBlock_SetModelValue(block, static_cast<uint8_t>(point->modelValue), point->joinCount <= 0 ? 1 : 0);
}
} // namespace

// 0x82615E80. Pairs each joined point with the joined block's point at the same place that joins back.
void vehicleBlock_MatchJoinedPoints(VehicleBlock* block)
{
    constexpr float kTolerance = 1e-5f; // flt_82109B08
    int32_t i = 0;
    for (VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point, ++i)
    {
        VehicleBlock* const other = point->joinedBlock;
        if (!other)
            continue;
        int32_t j = 0;
        for (VehicleBlockPoint* match = other->points; match < other->pointsEnd; ++match, ++j)
        {
            if (match->joinedBlock != block || std::fabs(match->position.x - point->position.x) > kTolerance ||
                std::fabs(match->position.y - point->position.y) > kTolerance ||
                std::fabs(match->position.z - point->position.z) > kTolerance)
                continue;
            point->matchedBlock = other;
            point->matchedPoint = j;
            point->isMatched = 1;
            point->matchedTurn = block->turn;
            match->matchedBlock = block;
            match->isMatched = 1;
            match->matchedPoint = i;
            match->matchedTurn = other->turn;
            break;
        }
    }
}

// 0x82616028. Unjoins the two blocks both ways; with effect, puffs effect 250 at the first point that was joined.
void vehicleBlock_DisconnectFrom(VehicleBlock* block, VehicleBlock* other, bool effect)
{
    constexpr int32_t kBreakEffect = 250;
    vehicleBlock_MatchJoinedPoints(block);
    const VehicleBlockPoint* first = nullptr;
    for (VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point)
    {
        if (point->joinedBlock != other)
            continue;
        if (!first)
            first = point;
        StepJoins(block, point, -1);
        point->joinedBlock = nullptr;
    }
    for (VehicleBlockPoint* point = other->points; point < other->pointsEnd; ++point)
    {
        if (point->joinedBlock != block)
            continue;
        point->joinedBlock = nullptr;
        StepJoins(other, point, -1);
    }
    Entity* const vehicle = block->vehicle;
    if (effect && first)
    {
        const Matrix44& m = vehicle->transform;
        const Vec4& p = first->position;
        const Vec4 position{p.x * m.r[0].x + p.y * m.r[1].x + p.z * m.r[2].x + m.r[3].x,
                            p.x * m.r[0].y + p.y * m.r[1].y + p.z * m.r[2].y + m.r[3].y,
                            p.x * m.r[0].z + p.y * m.r[1].z + p.z * m.r[2].z + m.r[3].z,
                            p.x * m.r[0].w + p.y * m.r[1].w + p.z * m.r[2].w + m.r[3].w};
        Entity_RunCalloutsAt(vehicle, kBreakEffect, &position);
    }
    if (vehicle)
        vehicle->groupsAreStale = 1;
}

// 0x82616198. Unjoins the block from every block it's joined to; unless quiet, pairs the points first and marks its
// vehicle.
void vehicleBlock_DisconnectAll(VehicleBlock* block, bool effect, bool quiet)
{
    if (!quiet)
        vehicleBlock_MatchJoinedPoints(block);
    for (VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point)
    {
        if (point->joinedBlock)
            vehicleBlock_DisconnectFrom(block, point->joinedBlock, effect);
    }
    if (!quiet && block->vehicle)
        block->vehicle->groupsAreStale = 1;
}

// 0x825DB5E8. Puts the block in the group and the list, then each joined block not yet in a group.
void VehicleBlock_AssignGroupRecursive(VehicleBlock* block, int32_t group, Array** list)
{
    block->group = group;
    *static_cast<VehicleBlock**>(Array_Push(list)) = block;
    for (const VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point)
    {
        if (point->joinedBlock && point->joinedBlock->group == -1)
            VehicleBlock_AssignGroupRecursive(point->joinedBlock, group, list);
    }
}

// 0x825D9808. Remakes the vehicle's groups of joined blocks, the one holding its kind 2 part first; gives the count.
int32_t Vehicle_BuildBlockGroups(Entity* vehicle)
{
    constexpr int32_t kDriverPart = 2;
    constexpr uint32_t kGroupCapacity = 80;
    InlineArray& groups = vehicle->blockGroups;
    for (Array** it = InlineArray_Begin<Array*>(groups); it < InlineArray_End<Array*>(groups); ++it)
        Mem_Free(*it);
    groups.end = groups.data;
    groups.count = 0;
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
        entry->block->group = -1;
    const auto startGroup = [&](VehicleBlock* block, int32_t group) {
        auto** const list = static_cast<Array**>(InlineArray_Push(&groups));
        *list = Array_Create(sizeof(VehicleBlock*), kGroupCapacity);
        VehicleBlock_AssignGroupRecursive(block, group, list);
    };
    int32_t count = 0;
    VehicleSeat* driver = nullptr;
    for (const VehiclePart* part = vehicle->parts; part < vehicle->partsEnd; ++part)
    {
        if (part->kind == kDriverPart)
        {
            driver = part->block;
            break;
        }
    }
    if (driver)
    {
        startGroup(reinterpret_cast<VehicleBlock*>(driver), 0);
        count = 1;
    }
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (entry->block->group != -1)
            continue;
        startGroup(entry->block, count);
        ++count;
    }
    return count;
}

// 0x825E82F8. Adds or takes one join from every point of the vehicle's blocks.
void Vehicle_StepPointJoinCounts(Entity* vehicle, bool add)
{
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        VehicleBlock* const block = entry->block;
        for (VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point)
            StepJoins(block, point, add ? 1 : -1);
    }
}

// 0x821E2598. Hands the message to the vehicle's blocks whose entry flags meet the mask.
void Vehicle_BroadcastMessageToBlocks(Entity* vehicle, void* message, uint32_t mask)
{
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (entry->flags & mask)
            SendMessage(entry->block, message);
    }
}

// 0x825EB068. Moves the vehicle's missingBlocks by the offset.
void Vehicle_ShiftMissingBlocks(Entity* vehicle, const uint32_t* offset)
{
    for (VehicleMissingBlock* it = InlineArray_Begin<VehicleMissingBlock>(vehicle->missingBlocks);
         it < InlineArray_End<VehicleMissingBlock>(vehicle->missingBlocks); ++it)
        it->cell = PackedGridPos_Add(it->cell, *offset);
}

// 0x825EDDA0. The block leaves the vehicle: its cell's mark clears, its class lets go of the vehicle, its bits go
// back, and a recording level script records event 32.
void Vehicle_RemoveBlock(Entity* vehicle, VehicleBlock* block, GameWorld* world)
{
    constexpr int32_t kEvent = 32;
    if (block->flags & 0x40)
        --vehicle->noEditBlockCount;
    for (VehicleMissingBlock* it = InlineArray_Begin<VehicleMissingBlock>(vehicle->missingBlocks);
         it < InlineArray_End<VehicleMissingBlock>(vehicle->missingBlocks); ++it)
    {
        if (it->cell == block->cell)
        {
            it->isFilled = 0;
            break;
        }
    }
    reinterpret_cast<VehicleBlockClass*>(block)->DetachFromVehicle(vehicle, world);
    Vehicle_TakeBlockButtons(vehicle, block);
    block->healthChanged = 1;
    block->healDelay = 0.0f;
    block->flashTime = 0.0f;
    block->health = block->maxHealth;
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    const ScriptHandle* const vehicleHandle = ScriptHandles_Find(&script->handles, vehicle, 0);
    const ScriptHandle* const blockHandle = ScriptHandles_Find(&script->handles, block, 0);
    if (!vehicleHandle || !blockHandle)
        return;
    BlockLeftEvent event{vehicleHandle->id, blockHandle->id};
    script->recorder->RecordEvent(script, kEvent, &event);
}

// 0x8254D9E8. The blocks' centre weighted by their mass, less the centroid, in the vehicle's space (outLocal) and
// turned and moved into the world; 0 without weight.
void Vehicle_ComputeBlocksCentreOfMass(const Array* blocks, const Vec4& centroid, const Vec4& position,
                                  const Vec4& rotation, Vec4* outWorld, Vec4* outLocal)
{
    Vec4 sum{};
    float weight = 0.0f;
    ForEachBlock(blocks, [&](const VehicleBlock* block) {
        const Vec4& mass = block->massProperties.centerOfMass;
        const Vec4 centre = Quat_Rotate(kBlockTurns[block->turn], Vec4{mass.x, mass.y, mass.z, 0.0f});
        const Vec4 offset = Sub(Add(PackedGridPos_ToVector(&block->cell), centre), centroid);
        const float w = block->massProperties.mass;
        sum = Vec4{offset.x * w + sum.x, offset.y * w + sum.y, offset.z * w + sum.z, offset.w * w + sum.w};
        weight += w;
    });
    Vec4 local{};
    if (weight > 0.0f)
    {
        const float scale = 1.0f / weight;
        local = Vec4{sum.x * scale, sum.y * scale, sum.z * scale, sum.w * scale};
    }
    if (outLocal)
        *outLocal = local;
    *outWorld = Add(position, Quat_Rotate(rotation, local));
}

// 0x823A5580. Spawns the entity's particle effect at the position, through a function-static params block.
bool Entity_RunCalloutsAt(Entity* entity, int32_t id, const Vec4* position)
{
    static ParticleSpawnParams params{}; // g_attachedFxSpawnParams
    params.position[0] = position->x;
    params.position[1] = position->y;
    params.position[2] = position->z;
    params.flags = 1;
    return Entity_RunCallouts(entity, id, &params);
}

// 0x825E8F80. With a duration and an effect manager, the trail starts at the vehicle and runs until the world's
// time plus the duration; else the vehicle has none.
void Vehicle_SpawnBreakOffSmokeTrail(Entity* vehicle, GameWorld* world, float duration)
{
    EffectManager* const manager = duration > 0.0f ? world->effectManager : nullptr;
    if (!manager)
    {
        vehicle->breakOffTrail = nullptr;
        return;
    }
    EffectSpawnBlock block{};
    block.position = vehicle->position;
    block.placedPosition = vehicle->position;
    std::memcpy(block.transform, &g_identityMatrix, sizeof(Matrix44));
    block.placedAxis = Vec4{0.0f, 1.0f, 0.0f, 0.0f};
    block.placedXAxis = Vec4{1.0f, 0.0f, 0.0f, 0.0f};
    block.placedYAxis = Vec4{0.0f, 0.0f, -1.0f, 0.0f};
    block.placementFlags[0] = 1;
    block.placementFlags[3] = 1;
    block.followedFrame = 0;
    block.boneIndex = 0xFFFFFFFFu;
    block.marker = kEffectSpawnMarker;
    AssetId id;
    NamedAssets_Find("vehicleBlockBreakOffSmokeTrail", &id);
    const float now = world->clock.time;
    vehicle->trailEndTime = now + duration;
    vehicle->breakOffTrail = Effect_Spawn(manager, &id, &block, true, 0, nullptr, now, -1.0f, nullptr, nullptr);
}

// 0x825ED570. Takes the blocks off the vehicle; unless detach, they become a new vehicle moving as they did, which
// takes its riders and groups and is told of the break up. origin gets how far the vehicle's own blocks moved.
Entity* Vehicle_SplitOffBlocks(Entity* vehicle, Array* blocks, uint32_t* origin, uint32_t* offset, int32_t groups,
                              bool usesBody, bool rebuild, bool detach, GameWorld* world)
{
    constexpr float kFastSplit = 10.0f;  // flt_821089C0
    constexpr float kTrailSpread = 3.0f; // flt_8210219C
    constexpr uint32_t kEditedBlocks = 0x200000;
    if (vehicle->world)
        world = vehicle->world;
    VehicleBlockGrid& grid = vehicle->blockGrid;
    if (grid.centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(&grid);
    const Vec4 rotation = vehicle->rotation;
    const Vec4 centroid = grid.centre;
    const Vec4 position = vehicle->position;

    // Riders in the leaving blocks are told; with someone aboard and none of them in these blocks, the blocks are
    // also stopped below.
    bool quiet = false;
    if (Vehicle_CountRiders(vehicle, 1))
    {
        quiet = true;
        ForEachBlock(blocks, [&](VehicleBlock* block) {
            const VehicleSeat* const seat = reinterpret_cast<const VehicleSeat*>(block);
            for (Entity* const occupant : {seat->firstRider, seat->secondRider, seat->thirdRider})
            {
                if (!occupant)
                    continue;
                OccupiedBlockDetachingMessage message;
                WorldMessage_Init(&message, kObjMsgBanjoActorOccupiedBlockDetaching);
                message.vehicle = vehicle;
                message.block = block;
                SendMessage(occupant, &message);
                quiet = false;
            }
        });
    }
    if (grid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&grid);
    Array* rest = Array_Create(sizeof(VehicleBlock*), grid.blockCount - Array_Count(blocks));
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (!HoldsBlock(blocks, entry->block))
            *static_cast<VehicleBlock**>(Array_Push(&rest)) = entry->block;
    }
    Vec4 splitWorld;
    Vec4 splitLocal;
    Vec4 restWorld;
    Vehicle_ComputeBlocksCentreOfMass(blocks, centroid, position, rotation, &splitWorld, &splitLocal);
    Vehicle_ComputeBlocksCentreOfMass(rest, centroid, position, rotation, &restWorld, nullptr);
    if (grid.centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(&grid);
    uint32_t splitCell;
    PackedGridPos_SetFromFloats(&splitCell, Add(splitLocal, grid.centre));
    if (offset)
        *offset = splitCell;
    Mem_Free(rest);

    // Each part's velocity at its centre: the vehicle's own, or its body's about its centre of mass.
    Vec4 restVelocity;
    Vec4 splitVelocity;
    if (!usesBody)
    {
        restVelocity = Add(Cross(vehicle->angularVelocity, Sub(restWorld, position)), vehicle->velocity);
        splitVelocity = Add(Cross(vehicle->angularVelocity, Sub(splitWorld, position)), vehicle->velocity);
    }
    else
    {
        void* const body = vehicle->rigidBody;
        const Vec4 centre = HavokEntity_CenterOfMass(body);
        const Vec4 linear = HavokRigidBody_LinearVelocity(body);
        const Vec4 angular = HavokRigidBody_AngularVelocity(body);
        splitVelocity = Add(Cross(angular, Sub(splitWorld, centre)), linear);
        restVelocity = Add(Cross(angular, Sub(restWorld, centre)), linear);
        Vehicle_ReleasePhysics(vehicle, world);
    }

    ForEachBlock(blocks, [&](VehicleBlock* block) {
        if (quiet)
        {
            reinterpret_cast<VehicleBlockClass*>(block)->OnDriverLeft(vehicle);
            const int32_t entries = static_cast<int32_t>(block->buttonEntryCount);
            for (int32_t i = 0; i < entries; ++i)
                vehicleBlock_StopFireEntry(block, vehicle, i);
        }
        GameWorld* const leaveWorld = world ? world : (g_currentWorldSlot ? g_currentWorldSlot->world : nullptr);
        Vehicle_RemoveBlock(vehicle, block, leaveWorld);
        if (detach)
            vehicleBlock_DisconnectAll(block, false, false);
    });

    Entity* split = nullptr;
    if (!detach)
    {
        SplitVehicleSpawner spawner(world, &splitWorld, &rotation);
        spawner.blocks = blocks;
        spawner.gameRef = static_cast<int32_t>(vehicle->gameRef);
        spawner.staysAfterGame = !vehicle->leavingGameRef && vehicle->gameRef;
        spawner.player = vehicle->ownerPlayer;
        spawner.typeBits = static_cast<int32_t>(vehicle->typeBits);
        split = SplitVehicleSpawner_Spawn(&spawner);
        if (vehicle->editorCount || vehicle->lastEditorCount || vehicle->isPickedUp || vehicle->wasPickedUp)
        {
            if (vehicle->lastEditorCount && !vehicle->editorCount)
                Vehicle_StepPointJoinCounts(split, false);
            if (!g_demoFlag[0])
            {
                BeingEditedChangeMessage message;
                WorldMessage_Init(&message, kObjMsgBanjoVehicleBlockBeingEditedChange);
                message.isEdited = 0;
                Vehicle_BroadcastMessageToBlocks(split, &message, kEditedBlocks);
            }
        }
        Vehicle_MoveRidersToSplit(vehicle, split);
        for (VehicleBlockEntry* entry = split->blocks; entry < split->blocksEnd; ++entry)
        {
            VehicleBlock* const block = entry->block;
            for (VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point)
            {
                if (point->joinedBlock && point->joinedBlock->vehicle != split)
                    vehicleBlock_DisconnectFrom(block, point->joinedBlock, true);
            }
        }
        split->velocity = splitVelocity;
        split->hasNoDrivenWheels = vehicle->hasNoDrivenWheels;
        Entity_SetProbeVolumeShare(split, vehicle->probeVolumeShare);

        // The trail lasts as long as the split's speed, or 10 to 13 seconds past 10.
        float duration = std::sqrt(splitVelocity.x * splitVelocity.x + splitVelocity.y * splitVelocity.y +
                                   splitVelocity.z * splitVelocity.z);
        if (duration > kFastSplit)
        {
            g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
            const float unit = std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
            duration = unit * kTrailSpread + kFastSplit;
        }
        const LevelScript* const script = Level_CurrentScript();
        if (!script || !script->isReplay)
            Vehicle_SpawnBreakOffSmokeTrail(split, world, duration);
    }

    uint32_t moved;
    VehicleBlockGrid_NormalizeOrigin(&grid, &moved);
    if (split)
    {
        VehicleBlockGrid_NormalizeOrigin(&split->blockGrid, nullptr);
        if (vehicle->vehicleFlags & 0x2000)
            split->vehicleFlags |= 0x2000;
    }
    if (groups)
    {
        Vehicle_BuildBlockGroups(vehicle);
        if (split) // the Xbox doesn't check
            Vehicle_BuildBlockGroups(split);
    }
    Vehicle_ShiftMissingBlocks(vehicle, &moved);
    if (origin)
        *origin = moved;
    if (rebuild)
    {
        Vehicle_BuildPhysicsBody(vehicle, world);
        Vehicle_BuildPhysicsParts(vehicle, world);
        Vehicle_CreateBreakableConstraint(vehicle, world);
        if (void* const body = vehicle->rigidBody)
        {
            hkpRigidBody_setPositionAndRotation(body, &restWorld, &rotation);
            HavokRigidBody_SetVelocities(body, restVelocity, Vec4{});
            auto* const actuator = static_cast<Actuator*>(vehicle->actuator);
            if (actuator && actuator->isActive)
                Actuator_SetTargets(actuator, restWorld, rotation);
        }
    }
    LevelScript_RecordTransformWithChild(vehicle);
    Entity_SetPositionAndRotation(vehicle, restWorld, rotation);
    LevelScript_RecordTransformWithChild(vehicle);
    if (!split)
        return nullptr;

    VehicleBreakUpMessage message;
    WorldMessage_Init(&message, kObjMsgBanjoSceneVehicleBreakUp);
    message.vehicle = vehicle;
    message.origin = moved;
    message.split = split;
    message.offset = splitCell;
    message.groups = groups;
    World_SendToObjects(world, &message);
    WorldMessages_Post(world, &message);
    SendMessage(split, &message);
    EnclosedAreas_AddSplitVehicle(&world->enclosedAreas, vehicle, split);
    if (vehicle->isGhost)
    {
        split->ghostTimeLeft = 5.0f;
        split->isGhost = 1;
        split->savedOpacity = split->colour.w;
    }
    const float tint = vehicle->colour.w;
    if (tint != 1.0f)
    {
        split->colour.w = tint;
        split->colourWeight = 1.0f;
        if (tint >= 1.0f)
            split->drawFlags &= ~0x20u;
        else
            split->drawFlags |= 0x20u;
    }
    return split;
}

// 0x825F6F48. Sets or clears vehicleState's bits 0x20000, 0x40000, 0x80000 and 0x100000 by the four.
void Vehicle_SetPhysicsRunFlags(Entity* vehicle, bool a, bool b, bool c, bool d)
{
    const auto apply = [vehicle](uint32_t bit, bool on) {
        vehicle->vehicleState = on ? vehicle->vehicleState | bit : vehicle->vehicleState & ~bit;
    };
    apply(0x20000, a);
    apply(0x40000, b);
    apply(0x80000, c);
    apply(0x100000, d);
}

// 0x825E7F30. Sets the vehicle's edit bits and joins, tells its edited blocks unless a demo build, and steps its
// collision sound and effect counts.
void Vehicle_SetBeingEdited(Entity* vehicle, bool on)
{
    constexpr uint32_t kEditedBlocks = 0x200000;
    Vehicle_SetPhysicsRunFlags(vehicle, !on, !on, on, !on);
    Vehicle_ApplyPhysicsRunFlags(vehicle);
    Vehicle_StepPointJoinCounts(vehicle, on);
    if (!g_demoFlag[0])
    {
        BeingEditedChangeMessage message;
        WorldMessage_Init(&message, kObjMsgBanjoVehicleBlockBeingEditedChange);
        message.isEdited = on;
        Vehicle_BroadcastMessageToBlocks(vehicle, &message, kEditedBlocks);
    }
    const int32_t step = on ? 1 : -1;
    vehicle->collisionInfo.sounds.silenceCount += step;
    vehicle->collisionInfo.effects.holdCount += step;
}

// 0x825EBA90. The grid size that holds both vehicles' blocks, other's turned and moved to the offset.
uint32_t VehicleBlockGrid_GetMergedSize(VehicleBlockGrid* grid, VehicleBlockGrid* other,
                                              const uint32_t* offset, const Vec4* rotation)
{
    const int32_t otherX = VehicleBlockGrid_GetSize(other, 0);
    const int32_t otherY = VehicleBlockGrid_GetSize(other, 1);
    const uint32_t otherSize = PackedGridPos_Make(otherX - 1, otherY - 1, VehicleBlockGrid_GetSize(other, 2) - 1);
    const int32_t ownX = VehicleBlockGrid_GetSize(grid, 0);
    const int32_t ownY = VehicleBlockGrid_GetSize(grid, 1);
    const uint32_t ownCorner = PackedGridPos_Make(ownX - 1, ownY - 1, VehicleBlockGrid_GetSize(grid, 2) - 1);
    uint32_t otherCorner;
    PackedGridPos_Rotate(&otherCorner, rotation, &otherSize);
    const uint32_t corner = PackedGridPos_Add(*offset, otherCorner);
    const uint32_t zero = 0; // dword_82105E4C
    uint32_t min;
    uint32_t max;
    PackedGridPos_Min(&min, offset, &zero);
    PackedGridPos_Min(&min, &corner, &min);
    PackedGridPos_Max(&max, offset, &ownCorner);
    PackedGridPos_Max(&max, &corner, &max);
    return PackedGridPos_Add(PackedGridPos_Sub(max, min), PackedGridPos_Make(1, 1, 1));
}

// 0x82367C40. The entry whose z and y axes best match the two by their dot products added; -1 if none is positive.
int32_t BlockTurn_FindByAxes(const Vec4& z, const Vec4& y)
{
    constexpr float kSmallest = 1.17549435e-38f; // FLT_MIN
    int32_t best = -1;
    float bestScore = kSmallest;
    for (int32_t i = 0; i < 24; ++i)
    {
        const Vec4& axisZ = kBlockTurnZAxes[i];
        const Vec4& axisY = kBlockTurnYAxes[i];
        const float score = (y.x * axisY.x + y.y * axisY.y + y.z * axisY.z) +
                            (z.x * axisZ.x + z.y * axisZ.y + z.z * axisZ.z);
        if (score > bestScore)
        {
            bestScore = score;
            best = i;
        }
    }
    return best;
}

// 0x82244B68. Records the block's damageStage with event 28 when it changed since the last record.
void vehicleBlock_RecordDamageStage(VehicleBlock* block)
{
    constexpr int32_t kEvent = 28;
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    const uint32_t stage = block->damageStage;
    ScriptHandle* const handle = ScriptHandles_Find(&script->handles, block, 0);
    if (!handle)
        return;
    if (stage != handle->sentDamageStage)
    {
        BlockValueEvent event{handle->id, static_cast<int32_t>(block->damageStage)};
        script->recorder->RecordEvent(script, kEvent, &event);
    }
    handle->sentDamageStage = stage;
}

// 0x82615CC8. Joins the point to other, or unjoins it with null; each join moves maxHealth by a quarter of baseHealth.
void vehicleBlock_SetPointJoin(VehicleBlock* block, VehicleBlockPoint* point,
                                   VehicleBlock* other)
{
    constexpr float kJoinShare = 0.25f;
    if (point->joinedBlock != other && point->joinedBlock)
    {
        block->healthChanged = 1;
        block->maxHealth = block->maxHealth - block->baseHealth * kJoinShare;
        block->health = block->healthShare * block->maxHealth;
    }
    if (other)
    {
        block->healthChanged = 1;
        block->maxHealth = block->baseHealth * kJoinShare + block->maxHealth;
        block->health = block->healthShare * block->maxHealth;
    }
    point->joinedBlock = other;
    StepJoins(block, point, other ? 1 : -1);
    if (point->effect)
    {
        if (other)
            Effect_Deactivate(point->effect);
        else
            Effect_Activate(point->effect);
    }
}

// 0x82615DC8. Joins each of the block's free points, both ways, to every point of other's within 0.4 of it.
void vehicleBlock_JoinNearbyPoints(VehicleBlock* block, VehicleBlock* other)
{
    constexpr float kReachSq = 0.16f;
    for (VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point)
    {
        if (point->joinedBlock)
            continue;
        for (VehicleBlockPoint* match = other->points; match < other->pointsEnd; ++match)
        {
            const Vec4 d = Sub(match->position, point->position);
            if (d.x * d.x + d.y * d.y + d.z * d.z > kReachSq)
                continue;
            vehicleBlock_SetPointJoin(block, point, other);
            vehicleBlock_SetPointJoin(other, match, block);
        }
    }
}

// 0x8262A7E0. The wheel's turn against the kind 2 part in its group: that part's when their y axes match, the one
// nearest its z and the wheel's y when they're opposite, else unchanged.
int32_t vehicleBlockWheel_AlignTurnToSeat(VehicleBlock* block, Entity* vehicle, int32_t rotation)
{
    constexpr int32_t kDriverPart = 2;
    if (block->setting)
        return rotation;
    const VehiclePart* part = vehicle->parts;
    while (part < vehicle->partsEnd && part->kind != kDriverPart)
        ++part;
    const auto* const seat =
        part < vehicle->partsEnd ? reinterpret_cast<const VehicleBlock*>(part->block) : nullptr;
    if (!seat || seat->group != block->group)
        return rotation;
    const Vec4& y = kBlockTurnYAxes[rotation];
    const Vec4& seatY = kBlockTurnYAxes[seat->turn];
    if (seatY.x == y.x && seatY.y == y.y && seatY.z == y.z)
        return static_cast<int32_t>(seat->turn);
    if (seatY.x == -y.x && seatY.y == -y.y && seatY.z == -y.z)
        return BlockTurn_FindByAxes(kBlockTurnZAxes[seat->turn], y);
    return rotation;
}

// 0x821ECCE8. Unless its body is out of a world, refreshes the vehicle's box in its world's object grid once
// flagged (an active body flags it); without a box it takes default sizes.
void Vehicle_RefreshGridBox(Entity* vehicle)
{
    if (void* const body = vehicle->rigidBody)
    {
        if (hkpEntity_IsActive(body))
            vehicle->isGridBoxStale = 1;
        if (!HavokEntity_World(body))
            return;
    }
    if (!vehicle->isGridBoxStale)
        return;
    Vec4 min;
    Vec4 max;
    if (Vehicle_GetBodyBox(vehicle, &min, &max, false))
    {
        avatar_GetWorldAabb(vehicle, &min, &max);
        vehicle->gridEntry.min = min;
        vehicle->gridEntry.max = max;
        ObjectGrid_UpdateEntry(&vehicle->world->objectGrid, &vehicle->gridEntry);
    }
    else
    {
        vehicle->capsuleHeight = 1.0f;
        vehicle->capsuleBase.y = -0.5f;
        vehicle->capsuleRadius = 0.5f;
    }
    vehicle->isGridBoxStale = 0;
}

// 0x825D8D80. Pairs the block through FillNetPair and TakeNetPair with another flagged block of its kind: the
// vehicle's first, else the first on each of its attached entities.
void Vehicle_SyncBlockStateWithSameKind(Entity* vehicle, VehicleBlock* block)
{
    constexpr uint32_t kPaired = 0x10000;
    const auto matches = [block](const VehicleBlockEntry* entry) {
        return (entry->flags & kPaired) && entry->block != block && entry->block->kind == block->kind;
    };
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (!matches(entry))
            continue;
        int32_t pair[2] = {0, 0};
        reinterpret_cast<VehicleBlockClass*>(entry->block)->FillNetPair(vehicle, pair);
        reinterpret_cast<VehicleBlockClass*>(block)->TakeNetPair(vehicle, pair);
        return;
    }
    for (Entity** it = vehicle->attached; it < vehicle->attachedEnd; ++it)
    {
        Entity* const owner = *it;
        for (VehicleBlockEntry* entry = owner->blocks; entry < owner->blocksEnd; ++entry)
        {
            if (!matches(entry))
                continue;
            int32_t pair[2] = {0, 0};
            reinterpret_cast<VehicleBlockClass*>(entry->block)->FillNetPair(owner, pair);
            reinterpret_cast<VehicleBlockClass*>(block)->TakeNetPair(vehicle, pair);
            break;
        }
    }
}

// 0x8260E228. The block's transform on its vehicle: its turn, placed at its cell about the grid's centroid.
void vehicleBlock_UpdateLocalTransform(Entity* vehicle, VehicleBlock* block)
{
    const uint32_t cell = block->cell;
    Vec4 position;
    VehicleBlockGrid_GridPosToCentroidSpace(&vehicle->blockGrid, &cell, &position);
    block->localTransform = Matrix44_RotationQuaternion(kBlockTurns[block->turn]);
    block->localTransform.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
}

// 0x82615A80. Turns and places the block's points by its turn and localTransform's translation, counting the
// joined ones.
void vehicleBlock_PlacePoints(VehicleBlock* block)
{
    const Vec4 origin = block->localTransform.r[3];
    block->joinedPointCount = 0;
    for (VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point)
    {
        const Vec4& rotation = kBlockTurns[block->turn];
        const Vec4 local{point->localPosition.x, point->localPosition.y, point->localPosition.z, 0.0f};
        const Vec4 facing{point->localFacing.x, point->localFacing.y, point->localFacing.z, 0.0f};
        point->position = Add(origin, Quat_Rotate(rotation, local));
        point->facing = Vec3_Normalize(Quat_Rotate(rotation, facing));
        if (point->joinedBlock)
            ++block->joinedPointCount;
    }
}

namespace
{
struct VehicleMergeMessage : WorldMessage // objMsgId_Banjo_Scene_Vehicle_Merge, 16 bytes on the Xbox
{
    Entity* other;   // 0x04, the vehicle merged in
    Entity* vehicle; // 0x08
    void* responder; // 0x0C, read back once it's handled and asked to carry the vehicle after
};
struct PostMergeCarryRequestMessage : WorldMessage // objMsgId_Banjo_Actor_VehiclePostMergeCarryRequest, 8 bytes
{
    Entity* vehicle; // 0x04
};
} // namespace

// 0x825ECD28. Moves other's blocks and riders onto the vehicle, which grows to fit, and tells the world; origin gets
// how far the vehicle's own blocks moved. With wheels, wheels turn with the kind 2 part and unjoin.
int32_t Vehicle_MergeFrom(Entity* vehicle, Entity* other, const uint32_t* offset, int32_t rotation,
                                      uint32_t* origin, int32_t extra, int32_t wheels)
{
    constexpr int32_t kMaxBlocks = 250;
    constexpr uint32_t kWheel = 0x20;
    constexpr uint32_t kPaired = 0x10000;
    constexpr float kPercent = 0.01f;   // flt_821051C0
    constexpr float kMinValue = 0.001f; // flt_820FEFEC
    constexpr uint32_t kStages = 3;
    GameWorld* const otherWorld = other->world;
    GameWorld* const world = vehicle->world;
    const Vec4 turn = kBlockTurns[rotation];
    const int32_t riders = Vehicle_CountRiders(vehicle, 1);
    VehicleBlockGrid& grid = vehicle->blockGrid;
    if (grid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&grid);
    if (other->blockGrid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&other->blockGrid);
    if (static_cast<int32_t>(other->blockGrid.blockCount + grid.blockCount) + extra > kMaxBlocks)
        return 0;
    if (vehicle->editorCount > 0 && !other->isPickedUp)
        Vehicle_SetBeingEdited(other, true);
    VehicleBlockGrid_Resize(&grid, VehicleBlockGrid_GetMergedSize(&grid, &other->blockGrid, offset, &turn));
    uint32_t shift = 0;
    VehicleRider* const ridersEnd = InlineArray_End<VehicleRider>(other->riders);
    for (VehicleRider* rider = InlineArray_Begin<VehicleRider>(other->riders); rider < ridersEnd; ++rider)
        *static_cast<VehicleRider*>(InlineArray_Push(&vehicle->riders)) = *rider;

    // The world hears of the merge; while a level script replays, the other's world does when the vehicle has none.
    GameWorld* target = world;
    if (!target && otherWorld)
    {
        const LevelScript* const script = Level_CurrentScript();
        if (script && script->isReplay)
            target = otherWorld;
    }
    void* responder = nullptr;
    if (target)
    {
        VehicleMergeMessage message;
        WorldMessage_Init(&message, kObjMsgBanjoSceneVehicleMerge);
        message.other = other;
        message.vehicle = vehicle;
        World_SendToObjects(target, &message);
        WorldMessages_Post(target, &message);
        responder = message.responder;
        if (world)
            Vehicle_ReleasePhysics(vehicle, world);
    }
    if (otherWorld)
        Vehicle_ReleasePhysics(other, otherWorld);

    VehicleBlockEntry* const end = other->blocksEnd;
    for (VehicleBlockEntry* entry = other->blocks; entry < end; ++entry)
    {
        VehicleBlock* const block = entry->block;
        uint32_t cell;
        PackedGridPos_Rotate(&cell, &turn, &block->cell);
        const uint32_t position = PackedGridPos_Add(PackedGridPos_Add(*offset, cell), shift);
        const Vec4 blockTurn = Quat_Multiply(turn, kBlockTurns[block->turn]);
        Vehicle_RemoveBlock(other, block, world ? world : (g_currentWorldSlot ? g_currentWorldSlot->world : nullptr));
        uint32_t moved = 0; // the Xbox leaves it to the block's class
        Vehicle_AddBlock(vehicle, block, position, BlockTurn_FindNearest(blockTurn),
                                      &moved);
        if (world)
        {
            const float scale = world->level->vehicleParams.blockGlobals[4] * kPercent;
            if (block->healthShare < scale)
            {
                block->health = block->maxHealth * scale;
                uint32_t stage = 0;
                if (block->maxHealth >= kMinValue)
                {
                    block->healthShare = block->health / block->maxHealth;
                    const VehicleDamageStage* const stages = block->vehicle->world->level->vehicleParams.damageStages;
                    while (stage < kStages && block->healthShare < stages[stage].healthPercent * kPercent)
                        ++stage;
                }
                else
                {
                    block->healthShare = 1.0f;
                }
                block->damageStage = stage;
                vehicleBlock_RecordDamageStage(block);
            }
        }
        if (riders)
            reinterpret_cast<VehicleBlockClass*>(block)->OnDriverEntered(vehicle);
        if (entry->flags & kPaired)
            Vehicle_SyncBlockStateWithSameKind(vehicle, block);
        shift = PackedGridPos_Add(shift, moved);
    }

    uint32_t moved;
    VehicleBlockGrid_NormalizeOrigin(&grid, &moved);
    shift = PackedGridPos_Add(shift, moved);
    Vehicle_ShiftMissingBlocks(vehicle, &shift);
    if (origin)
        *origin = shift;
    if (wheels)
    {
        for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
        {
            if (!(entry->flags & kWheel))
                continue;
            VehicleBlock* const block = entry->block;
            block->turn = static_cast<uint32_t>(
                vehicleBlockWheel_AlignTurnToSeat(block, vehicle, static_cast<int32_t>(block->turn)));
            for (VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point)
            {
                if (point->joinedBlock)
                    vehicleBlock_DisconnectFrom(block, point->joinedBlock, false);
            }
        }
    }
    if (world)
    {
        for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
        {
            vehicleBlock_UpdateLocalTransform(vehicle, entry->block);
            vehicleBlock_PlacePoints(entry->block);
        }
        for (VehicleBlockEntry* a = vehicle->blocks; a < vehicle->blocksEnd; ++a)
        {
            for (VehicleBlockEntry* b = a + 1; b < vehicle->blocksEnd; ++b)
                vehicleBlock_JoinNearbyPoints(a->block, b->block);
        }
        Vehicle_BuildBlockGroups(vehicle);
        Vehicle_BuildPhysicsBody(vehicle, world);
        Vehicle_BuildPhysicsParts(vehicle, world);
        Vehicle_CreateBreakableConstraint(vehicle, world);
    }
    Vehicle_RefreshGridBox(vehicle);
    Entity_RemoveWithChildren(other, 0);
    if (responder)
    {
        PostMergeCarryRequestMessage message;
        WorldMessage_Init(&message, kObjMsgBanjoActorVehiclePostMergeCarryRequest);
        message.vehicle = vehicle;
        SendMessage(responder, &message);
    }
    return 1;
}
