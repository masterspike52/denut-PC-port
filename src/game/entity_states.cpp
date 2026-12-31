#include "game/entity_states.h"

#include <algorithm>
#include <bit>
#include <cstring>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/actor_net_object.h"
#include "game/actor_net_states.h"
#include "game/animation.h"
#include "game/challenges.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/garage_block_sets.h"
#include "game/level_script.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/net_actor_fields.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/worlds.h"

const char* const kActorBodyStateNames[162] = { // 0x82D9DA38
    "actorBodyStateId_Null",
    "actorBodyStateId_Alert",
    "actorBodyStateId_AlertAir",
    "actorBodyStateId_Anim2Stand",
    "actorBodyStateId_Anim2TreadWater",
    "actorBodyStateId_Attack",
    "actorBodyStateId_AttackAir",
    "actorBodyStateId_AttackInto",
    "actorBodyStateId_AttackIntoAir",
    "actorBodyStateId_AttackOutOf",
    "actorBodyStateId_AttackOutOfAir",
    "actorBodyStateId_AttackVehicle",
    "actorBodyStateId_Bounce",
    "actorBodyStateId_BurstFromWall",
    "actorBodyStateId_Carried",
    "actorBodyStateId_CatchBreath",
    "actorBodyStateId_Cheer",
    "actorBodyStateId_CheerAir",
    "actorBodyStateId_Chew",
    "actorBodyStateId_ClimbPole",
    "actorBodyStateId_Coast",
    "actorBodyStateId_CollectHappy",
    "actorBodyStateId_CollectWait",
    "actorBodyStateId_Cringe",
    "actorBodyStateId_Crouch",
    "actorBodyStateId_Debug",
    "actorBodyStateId_Dialog",
    "actorBodyStateId_Die",
    "actorBodyStateId_Dive",
    "actorBodyStateId_Dive2SwimStill",
    "actorBodyStateId_Dizzy",
    "actorBodyStateId_DizzyAir",
    "actorBodyStateId_DizzyWater",
    "actorBodyStateId_DizzyWaterSurface",
    "actorBodyStateId_DriveBuggy",
    "actorBodyStateId_DriveVehicle",
    "actorBodyStateId_DriveVehicleGunner",
    "actorBodyStateId_DriveVehicleGunnerGrenade",
    "actorBodyStateId_DriveVehiclePassenger",
    "actorBodyStateId_DroneAppearIn",
    "actorBodyStateId_DroneAppearOut",
    "actorBodyStateId_DroneCheer",
    "actorBodyStateId_DroneWait",
    "actorBodyStateId_Drop",
    "actorBodyStateId_DropLedge",
    "actorBodyStateId_Drown",
    "actorBodyStateId_Eat",
    "actorBodyStateId_EatInto",
    "actorBodyStateId_EatOutOf",
    "actorBodyStateId_Explode",
    "actorBodyStateId_FaintToDizzy",
    "actorBodyStateId_Fall",
    "actorBodyStateId_FallCrashLand",
    "actorBodyStateId_FallCrashLandDizzy",
    "actorBodyStateId_FallCrashLandGetUp",
    "actorBodyStateId_FallCrashLandRecover",
    "actorBodyStateId_FallCrashWater",
    "actorBodyStateId_Flip",
    "actorBodyStateId_FlipSwim",
    "actorBodyStateId_FlipTreadWater",
    "actorBodyStateId_Flipped",
    "actorBodyStateId_Fly",
    "actorBodyStateId_FlyStill",
    "actorBodyStateId_Flyback",
    "actorBodyStateId_FlybackAir",
    "actorBodyStateId_Frozen",
    "actorBodyStateId_FrozenWater",
    "actorBodyStateId_FrozenWaterSurface",
    "actorBodyStateId_GetUp",
    "actorBodyStateId_Hide",
    "actorBodyStateId_Hit",
    "actorBodyStateId_HitFreeze",
    "actorBodyStateId_HitWater",
    "actorBodyStateId_HitWaterSurface",
    "actorBodyStateId_Hover",
    "actorBodyStateId_HoverIdle",
    "actorBodyStateId_IntoSleep",
    "actorBodyStateId_IntoTreadWater",
    "actorBodyStateId_IntoWater",
    "actorBodyStateId_Jump",
    "actorBodyStateId_JumpAtVehicle",
    "actorBodyStateId_JumpAtVehicleAir",
    "actorBodyStateId_JumpAtVehicleWater",
    "actorBodyStateId_JumpFromClimbPole",
    "actorBodyStateId_JumpFromWater",
    "actorBodyStateId_JumpLand",
    "actorBodyStateId_JumpLandSoft",
    "actorBodyStateId_JumpSlam",
    "actorBodyStateId_JumpToRun",
    "actorBodyStateId_KnockDown",
    "actorBodyStateId_Land",
    "actorBodyStateId_LeapOutOfWay",
    "actorBodyStateId_LedgeGrab",
    "actorBodyStateId_Listen",
    "actorBodyStateId_PinballBumper",
    "actorBodyStateId_Push",
    "actorBodyStateId_PushSwim",
    "actorBodyStateId_PushSwimSurface",
    "actorBodyStateId_Reorient",
    "actorBodyStateId_ReorientAir",
    "actorBodyStateId_Roll",
    "actorBodyStateId_Rolling",
    "actorBodyStateId_RollingInto",
    "actorBodyStateId_RollingOutOf",
    "actorBodyStateId_SaveBlueprint",
    "actorBodyStateId_SaveBlueprintSwim",
    "actorBodyStateId_SaveBlueprintTreadWater",
    "actorBodyStateId_Scare",
    "actorBodyStateId_Shocked",
    "actorBodyStateId_Shoot",
    "actorBodyStateId_Shout",
    "actorBodyStateId_Shuffle",
    "actorBodyStateId_Sit",
    "actorBodyStateId_Skid",
    "actorBodyStateId_Sleep",
    "actorBodyStateId_Slide",
    "actorBodyStateId_Spin",
    "actorBodyStateId_SpinInto",
    "actorBodyStateId_Stand",
    "actorBodyStateId_StandAlert",
    "actorBodyStateId_StandIdle",
    "actorBodyStateId_Stunned",
    "actorBodyStateId_Suck",
    "actorBodyStateId_SuckOrBlow",
    "actorBodyStateId_SuckUp",
    "actorBodyStateId_SuddenStop",
    "actorBodyStateId_SummonVehicle",
    "actorBodyStateId_SummonVehicleSwim",
    "actorBodyStateId_SummonVehicleTreadWater",
    "actorBodyStateId_Swim",
    "actorBodyStateId_SwimStill",
    "actorBodyStateId_SwimSurface",
    "actorBodyStateId_TakeOff",
    "actorBodyStateId_Talk",
    "actorBodyStateId_Taunt",
    "actorBodyStateId_TechnicianIdle",
    "actorBodyStateId_TechnicianThink",
    "actorBodyStateId_TightRope",
    "actorBodyStateId_Tired",
    "actorBodyStateId_TiredInto",
    "actorBodyStateId_TiredOutOf",
    "actorBodyStateId_TreadWater",
    "actorBodyStateId_Turn",
    "actorBodyStateId_TurnSkid",
    "actorBodyStateId_TurnTreadWater",
    "actorBodyStateId_Wake",
    "actorBodyStateId_Walk",
    "actorBodyStateId_WalkAlert",
    "actorBodyStateId_WalkPanic",
    "actorBodyStateId_Whirlwind",
    "actorBodyStateId_WrenchAround",
    "actorBodyStateId_WrenchAroundInto",
    "actorBodyStateId_WrenchAroundOutOf",
    "actorBodyStateId_WrenchAroundToRun",
    "actorBodyStateId_WrenchIt",
    "actorBodyStateId_WrenchItSwim",
    "actorBodyStateId_WrenchWhirl",
    "actorBodyStateId_WrenchWhirlInto",
    "actorBodyStateId_WrenchWhirlOutOf",
    "actorBodyStateId_WrenchWhirlUnderwater",
    "actorBodyStateId_WrenchWhirlUnderwaterInto",
    "actorBodyStateId_WrenchWhirlUnderwaterOutOf",
};

namespace
{
// ActorBodyClass's table, seen as a virtual one.
class ActorBodyVirtualTable
{
public:
    virtual void GetSize() = 0;
    virtual void Init() = 0;
    virtual void Destroy() = 0;
    virtual void HandleMessage() = 0;
    virtual void CreateNetObject() = 0;
    virtual void Step() = 0;
    virtual void EndStep() = 0;
    virtual void Move() = 0;
    virtual void MoveUncollided() = 0;
    virtual void LateStep() = 0;
    virtual int32_t GetStandState() = 0; // the state Vehicle_StandUpRiders puts it in, 0 for none
};

// The params of an object a state makes: the header, then its ActorBody as a 32-bit address.
struct StateObjectParams : ObjCreateParams
{
    uint32_t body; // 0x98
};

// The binary search both tables share: entries sorted by the name at their start.
template <typename T>
const T* FindSorted(const T* entries, uint32_t count, const char* name)
{
    int32_t low = 0;
    int32_t high = static_cast<int32_t>(count) - 1;
    while (low <= high)
    {
        const int32_t mid = (low + high) >> 1;
        const int compare = std::strcmp(entries[mid].name, name);
        if (compare == 0)
            return &entries[mid];
        if (compare < 0)
            low = mid + 1;
        else
            high = mid - 1;
    }
    return nullptr;
}

bool IsLocal(const Entity* entity)
{
    return entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0;
}

float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525 + 1013904223;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFF) | 0x3F800000) - 1.0f;
}

Object* MakeStateObject(ActorBody* ac8, const AssetId* id)
{
    auto* const params = static_cast<StateObjectParams*>(Asset_AllocCopy(id));
    params->body = Caff_Address(ac8);
    Object* const object = Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr);
    Mem_Free(params);
    return object;
}
} // namespace

// 0x821C5540
const ActorBodyStateEntry* actorBody_FindState(const ActorBodyStateTable* states, int32_t state)
{
    if (!states)
        return nullptr;
    return FindSorted(states->states, states->count, kActorBodyStateNames[state]);
}

// 0x822495A8
int32_t actorBody_ChangeState(ActorBody* ac8, int32_t state)
{
    if (!ac8->states.states)
        return 0;
    const ActorBodyStateEntry* const entry = actorBody_FindState(&ac8->states, state);
    return entry ? actorBody_EnterState(ac8, entry, state) : 0;
}

// 0x8227C7F8
int32_t actorBody_EnterState(ActorBody* ac8, const ActorBodyStateEntry* entry, int32_t state)
{
    ac8->isChangingState = 1;
    if (ac8->move)
    {
        Object_DestroyAndFree(ac8->move);
        ac8->move = nullptr;
    }
    if (ac8->stateObject)
    {
        Object_DestroyAndFree(ac8->stateObject);
        ac8->stateObject = nullptr;
    }
    ac8->state = 0;
    ac8->stateEntry = nullptr;
    if (entry->animationName[0])
        Entity_PlayAnimByName(ac8->entity, entry->animationName, ac8->hasAnimationSuffix ? ac8->animationSuffix : nullptr);
    ac8->stateEntry = entry;
    ac8->state = state;
    ac8->currentAttack = nullptr;
    if (entry->moveParams)
        ac8->move = MakeStateObject(ac8, &entry->moveParams);
    if (entry->stateParams)
        ac8->stateObject = MakeStateObject(ac8, &entry->stateParams);

    Entity* const entity = ac8->entity;
    if (IsLocal(entity) && entity->netObject)
        ActorNetObj_SetState(entity->netObject, state);
    LevelScript_MarkTransformUnsent(entity);
    ac8->isChangingState = 0;
    return 1;
}

// 0x821C57B0
const EntityAnimEntry* EntityAnimSet_Find(const EntityAnimSet* set, const char* name)
{
    return FindSorted<EntityAnimEntry>(set->entries, set->count, name);
}

// 0x8229BE40. Names come from 64-byte fields, so the part before the '?' always fits the buffer.
const EntityAnimEntry* Entity_PickAnim(Entity* entity, const char* name, const char* suffix)
{
    const EntityAnimSet* const set = entity->animSet;
    if (!set || !name)
        return nullptr;
    char buffer[0x40];
    if (suffix)
    {
        String_Printf(buffer, sizeof(buffer), "%s_%s", name, suffix);
        return EntityAnimSet_Find(set, buffer);
    }
    const char* const mark = std::strchr(name, '?');
    if (!mark)
        return EntityAnimSet_Find(set, name);

    const size_t length = std::min(static_cast<size_t>(mark - name), sizeof(buffer) - 1);
    std::memcpy(buffer, name, length);
    char* const number = buffer + length;
    const size_t room = sizeof(buffer) - length;
    *number = 0;
    String_AppendInt(number, room, 1);
    if (!EntityAnimSet_Find(set, buffer))
        return nullptr;
    int32_t count = 0;
    do
    {
        *number = 0;
        String_AppendInt(number, room, ++count + 1);
    } while (EntityAnimSet_Find(set, buffer));

    const EntityAnimEntry* picked;
    for (;;)
    {
        const int32_t index = static_cast<int32_t>(RandomUnit() * static_cast<float>(count));
        *number = 0;
        String_AppendInt(number, room, index + 1);
        picked = EntityAnimSet_Find(set, buffer);
        if (entity->lastAnimVariant != picked || count == 1)
            break;
    }
    entity->lastAnimVariant = picked;
    return picked;
}

// 0x821C5848. The Xbox hands the mix the entry's address as animEntry; only its low 32 bits fit here.
int32_t Entity_PlayAnimEntry(Entity* entity, const EntityAnimEntry* entry)
{
    const float weight = entity->hasAnimWeight ? entity->animWeight : -1.0f;
    AnimMixParams params;
    params.speed = entry->speed;
    params.blendType = static_cast<uint32_t>(entry->blendMode);
    params.layerFade = entry->layerFadeTime;
    params.startTime = entity->keepsAnimTime ? -1.0f : entry->startTime;
    params.wrapMode = entry->playMode;
    params.endMode = static_cast<uint32_t>(entry->endMode);
    params.playFade = weight < 0.0f ? entry->playFadeTime : weight;
    params.eventsId = entry->events;
    params.animEntry = Caff_Address(entry);
    params.rootLockFlags = (entity->usesFirstMixFlag ? 1u : 0u) | (entity->usesSecondMixFlag ? 2u : 0u);
    const int32_t result = avatar_PlayAnimInSlot(entity, entry->slot, &params, &entry->animation);
    entity->keepsAnimTime = 0;
    entity->hasAnimWeight = 0;
    entity->usesFirstMixFlag = 0;
    entity->usesSecondMixFlag = 0;
    return result;
}

// 0x82265BD0
const EntityAnimEntry* Entity_PlayAnimByName(Entity* entity, const char* name, const char* suffix)
{
    if (!entity->animSet)
        return nullptr;
    const EntityAnimEntry* const entry = Entity_PickAnim(entity, name, suffix);
    if (entry)
        Entity_PlayAnimEntry(entity, entry);
    return entry;
}

// 0x8227EFD8. A value the linked object doesn't take yet stays in pendingState until the next change replaces it.
void ActorNetObj_SetState(MultiplayerObject* object, int32_t state)
{
    Object* const linked = object->linkedObject;
    if (object->pendingState)
        object->pendingState->Destroy(1);
    ActorNetObjVDTStateDefault* const value = static_cast<ActorNetObj*>(object)->CreateStateSyncData(state);
    object->pendingState = value;
    if (!value->TakeStateFrom(reinterpret_cast<Entity*>(linked)))
        return;
    NetField_SetRefPtr(&static_cast<ActorNetFields*>(object->fields)->state, value);
    object->pendingState = nullptr;
}

// 0x825F6630
int32_t Vehicle_StandUpRiders(Entity* vehicle)
{
    int32_t found = 0;
    for (const VehiclePart* part = vehicle->parts; part < vehicle->partsEnd; ++part)
    {
        const Entity* const rider = part->block->firstRider;
        if (!rider)
            continue;
        ActorBody* const ac8 = rider->body;
        if (!ac8->state)
            continue;
        if (const int32_t state = reinterpret_cast<ActorBodyVirtualTable*>(ac8)->GetStandState())
            actorBody_ChangeState(ac8, state);
        found = 1;
    }
    return found;
}

// 0x825424C8. The end of the level's entities is read once, as on the Xbox.
void World_RemoveLocalVehicles(GameWorld* world, Entity* except, const Profile* player)
{
    WorldLevel* const level = world->level;
    if (!level)
        return;
    if (!g_demoFlag[0])
    {
        Entity** const end = InlineArray_End<Entity*>(level->vehicles);
        for (Entity** it = InlineArray_Begin<Entity*>(level->vehicles); it < end; ++it)
        {
            Entity* const entity = *it;
            if (except && entity == except)
                continue;
            if (!IsLocal(entity) || (player && entity->ownerPlayer != player))
                continue;
            Vehicle_StandUpRiders(entity);
            Entity_RemoveWithChildren(entity, 0);
        }
    }
    for (uint32_t i = 0; i < 2; ++i)
    {
        Profile* const profile = Session_GetLocalPlayerInSlot(i, false);
        if (!profile)
            continue;
        const uint32_t slot = Player_SlotFromController(profile);
        for (GarageBlock* entry = InlineArray_Begin<GarageBlock>(g_garageBlocks);
             entry < InlineArray_End<GarageBlock>(g_garageBlocks); ++entry)
            entry->counts[slot].remaining = entry->counts[slot].total;
    }
}
