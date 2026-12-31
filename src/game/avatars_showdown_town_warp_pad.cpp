#include <algorithm>

#include "game/achievements.h"
#include "game/anim_events.h"
#include "game/avatar_step.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_showdown_town.h"
#include "game/avatars_showdown_town_util.h"
#include "game/entity_math.h"
#include "game/level_elements.h"
#include "game/script_conditions.h"
#include "game/ui.h"
#include "game/vehicle_spawn.h"
#include "game/warp_pad.h"

using namespace showdown_town;

namespace
{
constexpr int32_t kWarpPads = 6;
constexpr int32_t kPadProgressSet = 1;
constexpr uint32_t kRideCanWarp = 0x8000; // in the ride's vehicleState
constexpr uint32_t kOnWarpPad = 0x4000;   // in the player's blockedButtons
constexpr uint32_t kButtonWarp = 0x4000;
constexpr float kDialogWait = 60.0f;

// The states SetState takes.
enum : int32_t
{
    kLocked,
    kLowered,
    kIdle,
    kPrompt,
    kMenu,
    kPicked,
};

EntityAvatarWarpPadState& Warp(Entity* entity)
{
    return entity->warpPad;
}

Entity** Find(const InlineArray& entities, const void* entity)
{
    Entity** const end = InlineArray_End<Entity*>(entities);
    Entity** const found = std::find(InlineArray_Begin<Entity*>(entities), end, entity);
    return found == end ? nullptr : found;
}

bool IsOn(const EntityAvatarWarpPadState& warp, const Entity* entity)
{
    return Find(warp.entitiesOnPad, entity) != nullptr;
}

void Drop(InlineArray* entities, const void* entity)
{
    if (Entity** const found = Find(*entities, entity))
        InlineArray_RemoveUnordered(entities, found);
}

void PushOnce(InlineArray* entities, Entity* entity)
{
    if (!Find(*entities, entity))
        *static_cast<Entity**>(InlineArray_Push(entities)) = entity;
}

// The box its phantom covers, from a unit below the pad.
void PhantomBox(Entity* entity, Vec4 (&box)[2])
{
    const EntityAvatarWarpPadState& warp = Warp(entity);
    const float half = warp.isPhantomEnlarged ? warp.phantomHalfWidth * 3.0f : warp.phantomHalfWidth;
    const Vec4& position = entity->position;
    box[0] = Vec4_Sub(position, Vec4{half, 1.0f, half, 0.0f});
    box[1] = Vec4_Add(position, Vec4{half, warp.phantomHeight, half, 0.0f});
}

bool OtherPadUnlocked(const EntityAvatarWarpPadState& warp)
{
    for (int32_t i = 0; i < kWarpPads; ++i)
    {
        if (i != warp.padId &&
            Player_IsProgressFlagSet(g_session.players[0], kPadProgressSet, static_cast<uint32_t>(i)))
            return true;
    }
    return false;
}

// Whether the player using the pad is still on it in a ride that can warp.
bool CanWarp(const EntityAvatarWarpPadState& warp)
{
    if (!IsOn(warp, warp.player))
        return false;
    const Entity* const ride = warp.player->ride;
    return ride && (ride->vehicleState & kRideCanWarp);
}

// Marks the player as on a pad and gives whether they press its button.
bool PressesWarp(Entity* player)
{
    const WorldPad* const pad = Entity_GetUsablePad(player);
    if (!pad)
        return false;
    player->blockedButtons |= kOnWarpPad;
    return (pad->state.samples[pad->state.latestIndex].pressed & kButtonWarp) != 0;
}

// A player on the idle pad gets the prompt in a ride that can warp, and on foot a dialog now and then.
void StepIdle(Entity* entity, GameWorld* world)
{
    EntityAvatarWarpPadState& warp = Warp(entity);
    if (warp.dialogWait != 0.0f)
        warp.dialogWait = std::max(warp.dialogWait - entity->frameTime, 0.0f);
    if (!warp.entitiesOnPad.count || !OtherPadUnlocked(warp))
        return;
    Entity* const player = World_GetLocalPlayerActor(world);
    if (!IsOn(warp, player))
        return;
    if (const Entity* const ride = player->ride)
    {
        if (ride->vehicleState & kRideCanWarp)
        {
            warp.player = player;
            EntityAvatarShowDownTownWarpPad_SetState(entity, kPrompt);
        }
        return;
    }
    if (warp.dialogWait != 0.0f || !warp.dialogs[2] || !World_CanTakeScriptRequest(world))
        return;
    RingQueueHolder* const queue = world->level->dialogQueue;
    if (Dialog_IsLinePlaying(queue))
        return;
    Dialog_QueueAsset(queue, &warp.dialogs[2], nullptr, g_session.players[0], "", 1, nullptr, 0, nullptr, 0, 0, 0,
                         0);
    warp.dialogWait = kDialogWait;
}

// Steps the state and gives whether the pad has the player's body hold its place.
bool StepState(Entity* entity, GameWorld* world)
{
    EntityAvatarWarpPadState& warp = Warp(entity);
    switch (warp.state)
    {
    case kLocked:
    {
        Entity* const player = World_GetLocalPlayerActor(world);
        if (!IsOn(warp, player) || !World_CanTakeScriptRequest(world))
            return false;
        if (EntityAvatarShowDownTownWarpPad_Unlock(entity, world))
        {
            warp.player = player;
            EntityAvatarShowDownTownWarpPad_SetState(entity, kLowered);
        }
        else
        {
            EntityAvatarShowDownTownWarpPad_SetState(entity, kIdle);
        }
        return false;
    }
    case kLowered:
        return true;
    case kIdle:
        StepIdle(entity, world);
        return false;
    case kPrompt:
        if (!CanWarp(warp))
        {
            EntityAvatarShowDownTownWarpPad_SetState(entity, kIdle);
            return false;
        }
        if (!PressesWarp(warp.player))
            return false;
        EntityAvatarShowDownTownWarpPad_SetState(entity, kMenu);
        return true;
    case kMenu:
        if (IsOn(warp, warp.player))
            return true;
        EntityAvatarShowDownTownWarpPad_SetState(entity, kIdle);
        return false;
    case kPicked:
        return static_cast<int32_t>(warp.warpMode) < 2;
    default:
        return false;
    }
}

// Notes the pad for the others' menus and puts its phantom in the world.
void Inserted(Entity* entity, GameWorld* world)
{
    EntityAvatarWarpPadState& warp = Warp(entity);
    WarpPadPlacement& entry = world->level->warpPads[warp.padId];
    entry.position = entity->position;
    QuaternionToAngles(entity->rotation, entry.angles);
    entry.isSet = 1;
    entry.isUnlocked =
        Player_IsProgressFlagSet(g_session.players[0], kPadProgressSet, static_cast<uint32_t>(warp.padId));
    constexpr uint32_t kFilterInfo = 0x1C;
    Vec4 box[2];
    PhantomBox(entity, box);
    warp.phantom = avatars_misc::NewPhantom(box[0], box[1], kFilterInfo);
    HavokWorldObject_SetUserData(warp.phantom, entity);
    WorldPhysics_AddPhantom(&world->physics, warp.phantom, 0);
}

void Removed(Entity* entity, const void* object)
{
    EntityAvatarWarpPadState& warp = Warp(entity);
    Drop(&warp.entitiesOnPad, object);
    Drop(&warp.warpedEntities, object);
    if (object == warp.player)
    {
        EntityAvatarShowDownTownWarpPad_SetState(entity, kIdle);
    }
    else if (object == entity)
    {
        EntityAvatarShowDownTownWarpPad_SetState(entity, kIdle);
        if (warp.phantom)
        {
            avatars_misc::FreePhantom(entity->world, static_cast<HavokReferencedObject*>(warp.phantom));
            warp.phantom = nullptr;
        }
    }
}
} // namespace

// 0x82426070
const ObjectClass* EntityAvatarShowDownTownWarpPad_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarShowDownTownWarpPad_GetSize;
        table.init = [](Object* object, const ObjCreateParams* params) {
            return EntityAvatarShowDownTownWarpPad_Init(AsEntity(object), static_cast<const WarpPadParams*>(params));
        };
        table.destroy = [](Object* object) { EntityAvatarShowDownTownWarpPad_Destroy(AsEntity(object)); };
        table.handleMessage = EntityAvatarShowDownTownWarpPad_HandleMessage;
        table.step = EntityAvatarShowDownTownWarpPad_Step;
        table.stepAfterPhysics = EntityAvatarShowDownTownWarpPad_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82426058
void EntityAvatarShowDownTownWarpPad_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(WarpPadParams);
}

// 0x82426220
void EntityAvatarShowDownTownWarpPad_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarWarpPadState& warp = Warp(entity);
    if (StepState(entity, world))
    {
        if (warp.hasLeavePlace)
        {
            ActorBody_SetCameraPlacement(warp.player->body, &warp.leavePosition, &warp.leaveRotation);
            warp.bodyHoldsLeavePlace = 1;
        }
    }
    else if (warp.bodyHoldsLeavePlace)
    {
        ActorBody* const body = warp.player->body;
        if (body->placesCamera)
        {
            body->cameraJumps = 1;
            body->releasesCamera = 1;
        }
        warp.bodyHoldsLeavePlace = 0;
    }
    avatar_Step(entity, world);
}

// 0x82426588
void EntityAvatarShowDownTownWarpPad_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarWarpPadState& warp = Warp(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
        avatar_HandleMessage(object, message);
        Inserted(entity, static_cast<const WorldMessageWorld*>(message)->world);
        return;
    case kObjMsgSceneAvatarRemoved:
        Removed(entity, static_cast<const WorldMessageAvatarInserted*>(message)->object);
        break;
    case kObjMsgSceneBegin:
        EntityAvatarShowDownTownWarpPad_SetUpLeavePlace(entity);
        break;
    case kObjMsgBanjoDialogEnded:
        if (warp.unlockDialogId != -1 && static_cast<const WorldMessageDialogEnded*>(message)->dialog->id == warp.unlockDialogId)
        {
            warp.unlockDialogId = -1;
            EntityAvatarShowDownTownWarpPad_SetState(entity, kIdle);
        }
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82426940. Gathers what's in the phantom, a vehicle's driver too, then does avatar_StepAfterPhysics's last three steps.
void EntityAvatarShowDownTownWarpPad_StepAfterPhysics(Entity* entity, GameWorld*)
{
    constexpr uint32_t kWarpsProperty = 0x201D;
    constexpr uint32_t kVehicleProperty = 0x2009;
    EntityAvatarWarpPadState& warp = Warp(entity);
    if (warp.phantom)
    {
        if (warp.rebuildsPhantom)
        {
            Vec4 box[2];
            PhantomBox(entity, box);
            hkpAabbPhantom_SetAabb(static_cast<HavokAabbPhantom*>(warp.phantom), box);
            warp.rebuildsPhantom = 0;
        }
        warp.entitiesOnPad.count = 0;
        warp.entitiesOnPad.end = warp.entitiesOnPad.data;
        for (int32_t i = 0; i < HavokPhantom_OverlapCount(warp.phantom); ++i)
        {
            void* const body = HavokCollidable_Entity(HavokPhantom_OverlapCollidable(warp.phantom, i));
            if (!body || !HavokEntity_HasProperty(body, kWarpsProperty))
                continue;
            auto* const owner = static_cast<Entity*>(HavokEntity_UserData(body));
            if (!owner)
                continue;
            PushOnce(&warp.entitiesOnPad, owner);
            if (!HavokEntity_HasProperty(body, kVehicleProperty))
                continue;
            if (Entity* const driver = Vehicle_GetDriver(owner))
                PushOnce(&warp.entitiesOnPad, driver);
        }
    }
    avatar_UpdateNetFollow(entity);
    Entity_UpdateCollisionSoundsAndEffects(entity);
    MovingPartList_UpdateSoundsAndEffects(&entity->movingPartList, entity->world);
}

// 0x82428050. Where the player leaves the pad: its level element's place, turned to face the other way.
void EntityAvatarShowDownTownWarpPad_SetUpLeavePlace(Entity* entity)
{
    if (!entity->linkedElementId)
        return;
    EntityAvatarWarpPadState& warp = Warp(entity);
    const LevelElementLists* const lists = entity->world->elementLists;
    float angles[3];
    LevelElements_GetPosition(lists, entity->linkedElementId, &warp.leavePosition);
    LevelElements_GetAngles(lists, entity->linkedElementId, angles);
    angles[0] = -angles[0];
    angles[1] += 3.1415927f;
    warp.leaveRotation = Quat_Normalize(Quat_FromEuler(angles));
    warp.hasLeavePlace = 1;
}
