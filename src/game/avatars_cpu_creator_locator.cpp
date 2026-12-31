#include "game/avatars_cpu_creator_locator.h"

#include <algorithm>
#include <cmath>

#include "game/avatar_callouts.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_showdown_town.h"
#include "game/entity_math.h"
#include "game/floaty_action.h"
#include "game/hud_indicators.h"
#include "game/level_script.h"
#include "game/session.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kCalloutWrongVehicle = 81;
constexpr int32_t kCalloutRightVehicle = 237;
constexpr int32_t kCalloutTurnedOff = 247;
constexpr int32_t kCalloutTurnedOn = 248;

constexpr uint32_t kStateOff = 0;
constexpr uint32_t kStateOn = 1;
constexpr uint32_t kStateChallengeOff = 2;
constexpr uint32_t kStateLooking = 3;
constexpr uint32_t kStateHolding = 4;

constexpr int32_t kVehicleType = 385;
constexpr float kIndicatorHeight = 8.5f;
constexpr float kTwoPi = 6.2831855f;
constexpr float kPulseSpeed = 2.5132742f;
constexpr uint32_t kSeeThrough = 0x20;      // of an entity's drawFlags
constexpr uint32_t kHologramFlag = 0x100;   // of a vehicle's vehicleFlags
constexpr const char* kEffectLocator = "effectLocator1";
constexpr const char* kEnergyLocator = "energyLocator1";

EntityAvatarCPUGamePlayCreatorLocatorState& Fields(Entity* entity)
{
    return entity->cpuGamePlayCreatorLocator;
}

// Where its shape is, for the kinds that have a centre.
Vec4 ShapeCentre(const Entity* entity, const GameWorld* world)
{
    const LevelShape* const shape =
        ShapeById(world->levelShapes, static_cast<uint16_t>(entity->cpuGamePlayCreatorLocator.levelShape));
    return shape && shape->type <= 2 ? shape->center : Vec4{};
}

// How a vehicle is turned to have its shortest side up.
Vec4 RotationFor(Entity* vehicle)
{
    const auto z = static_cast<float>(VehicleBlockGrid_GetSize(&vehicle->blockGrid, 2));
    const auto y = static_cast<float>(VehicleBlockGrid_GetSize(&vehicle->blockGrid, 1));
    const auto x = static_cast<float>(VehicleBlockGrid_GetSize(&vehicle->blockGrid, 0));
    return x < y || z < y ? kQuarterTurnX : kIdentityRotation;
}

// Makes the see-through vehicle in the middle of its shape.
void SpawnWanted(Entity* entity, GameWorld* world)
{
    EntityAvatarCPUGamePlayCreatorLocatorState& own = Fields(entity);
    own.shapeCentre = ShapeCentre(entity, world);
    BlueprintAssetSpawner spawn(world, &own.blueprint, &own.shapeCentre, &kIdentityRotation);
    Entity* const vehicle = spawn.SpawnIntoWorld();
    own.wantedVehicle = vehicle;
    if (!vehicle)
        return;
    Entity_RemoveFromPhysicalList(vehicle, true);
    Entity_RemoveFromVisibleList(vehicle);
    vehicle->colour.w = 0.4f;
    vehicle->colourWeight = 1.0f;
    vehicle->drawFlags |= kSeeThrough;
    vehicle->vehicleFlags |= kHologramFlag;
}

// Ends the rocking of the body, if there's any.
void StopRocking(EntityAvatarCPUGamePlayCreatorLocatorState& own, void* body)
{
    HavokActionFloaty* const action = own.rockAction;
    if (!action)
        return;
    if (void* const world = HavokAction_World(action))
        hkpWorld_RemoveAction(world, action);
    hkpArrayAction_RemoveEntity(action, body);
    HavokReferencedObject_RemoveReference(action);
    own.rockAction = nullptr;
}

void LetGo(EntityAvatarCPUGamePlayCreatorLocatorState& own)
{
    if (own.heldVehicle)
        StopPulling(own.heldVehicle);
    own.heldVehicle = nullptr;
}

// Takes hold of the vehicle, which has the shape it wants.
void Take(Entity* entity, Entity* vehicle, GameWorld* world)
{
    EntityAvatarCPUGamePlayCreatorLocatorState& own = Fields(entity);
    own.holdPosition = ShapeCentre(entity, world);
    own.holdRotation = RotationFor(vehicle);
    own.heldVehicle = vehicle;
    own.rockAction = NewAction<HavokActionFloaty>(5.0f, 300.0f, 2.0f);
    hkpArrayAction_AddEntity(own.rockAction, vehicle->rigidBody);
    AddAction(&world->physics, own.rockAction);
    ++vehicle->noCarryCount;
    EntityAvatarCPUGamePlayCreatorLocator_SetActive(entity, 0);
    EntityAvatarCPUGamePlayCreatorLocator_ShowEffects(entity, 1);
    Entity_RunCallouts(entity, kCalloutRightVehicle, nullptr);
    own.state = kStateHolding;
}

// Looks for the vehicle it wants among what's in its shape.
void Look(Entity* entity, GameWorld* world)
{
    EntityAvatarCPUGamePlayCreatorLocatorState& own = Fields(entity);
    Entity* last = nullptr;
    for (int32_t i = 0; i < HavokPhantom_OverlapCount(own.shapePhantom); ++i)
    {
        Entity* const inside = OverlapEntity(own.shapePhantom, i);
        if (!inside)
            continue;
        last = inside;
        if (inside->tag == kVehicleType && Vehicle_HasSameBlocks(inside, own.wantedVehicle))
            Take(entity, inside, world);
    }
    if (HavokPhantom_OverlapCount(own.shapePhantom) == 0)
    {
        own.lastVisitor = nullptr;
        return;
    }
    if (own.lastVisitor != last && last && own.state != kStateHolding)
        Entity_RunCallouts(entity, kCalloutWrongVehicle, nullptr);
    own.lastVisitor = last;
}
} // namespace

// 0x824021C8
const ObjectClass* EntityAvatarCPUGamePlayCreatorLocator_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarCPUGamePlayCreatorLocator_GetSize;
        table.init = EntityAvatarCPUGamePlayCreatorLocator_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarCPUGamePlayCreatorLocator_HandleMessage;
        table.step = EntityAvatarCPUGamePlayCreatorLocator_Step;
        table.stepAfterPhysics = EntityAvatarCPUGamePlayCreatorLocator_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x824021B0. The Xbox's own entity is 2944 bytes.
void EntityAvatarCPUGamePlayCreatorLocator_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarCPUGamePlayCreatorLocatorParams);
}

// 0x82402258
int32_t EntityAvatarCPUGamePlayCreatorLocator_Init(Object* object, const ObjCreateParams* params)
{
    EntityAvatarCPUGamePlayCreatorLocatorState& own = Fields(AsEntity(object));
    const auto& locator = *static_cast<const EntityAvatarCPUGamePlayCreatorLocatorParams*>(params);
    own.isHologramShown = 0;
    own.challengeBits = locator.challengeBits;
    own.unk08 = locator.iconTexture;
    own.blueprint = locator.blueprint;
    own.holdTimeLeft = locator.holdTime;
    own.holdTime = locator.holdTime;
    own.levelShape = locator.levelShape;
    own.pulseSpeed = kPulseSpeed;
    own.pulseAngle = 0.0f;
    own.state = kStateOff;
    return 1;
}

// 0x824022C0
void EntityAvatarCPUGamePlayCreatorLocator_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarCPUGamePlayCreatorLocatorState& own = Fields(entity);
    if (own.state == kStateHolding && own.holdTimeLeft != 0.0f)
    {
        own.holdTimeLeft = std::max(own.holdTimeLeft - entity->frameTime, 0.0f);
        if (own.holdTimeLeft == 0.0f)
            own.isHoldDone = 1;
    }
    if (Entity* const wanted = own.wantedVehicle)
    {
        own.pulseAngle += own.pulseSpeed * entity->frameTime;
        if (own.pulseAngle > kTwoPi)
            own.pulseAngle = 0.0f;
        own.pulseAngle = std::min(std::max(own.pulseAngle, 0.0f), kTwoPi);
        if (own.state == kStateHolding || own.state == kStateLooking || own.state == kStateOn)
        {
            const float opacity = Clamp01((std::sin(own.pulseAngle) + 1.0f) * 0.5f + 0.5f);
            wanted->colourWeight = 1.0f;
            wanted->colour.w = opacity;
            if (opacity >= 1.0f)
                wanted->drawFlags &= ~kSeeThrough;
            else
                wanted->drawFlags |= kSeeThrough;
        }
        else
        {
            Entity_RemoveFromVisibleList(wanted);
            wanted->colour.w = 1.0f;
            wanted->colourWeight = 1.0f;
            wanted->drawFlags &= ~kSeeThrough;
        }
    }
    avatar_Step(entity, world);
}

// 0x82402448
void EntityAvatarCPUGamePlayCreatorLocator_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarCPUGamePlayCreatorLocatorState& own = Fields(entity);
    switch (own.state)
    {
    case kStateOff:
        if (own.heldVehicle)
        {
            StopRocking(own, own.heldVehicle->rigidBody);
            LetGo(own);
        }
        break;
    case kStateChallengeOff:
    case kStateLooking:
        Look(entity, world);
        break;
    case kStateHolding:
        if (own.heldVehicle)
            PullTo(own.heldVehicle, own.holdPosition, own.holdRotation);
        break;
    default:
        break;
    }
    if (own.wantedVehicle)
        PullTo(own.wantedVehicle, own.holdPosition, own.holdRotation);
    avatar_StepAfterPhysics(entity, world);
}

// 0x82402910. When it goes itself the Xbox hands Entity_RemoveWithChildren its wantedVehicle's address rather than the
// vehicle.
void EntityAvatarCPUGamePlayCreatorLocator_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarCPUGamePlayCreatorLocatorState& own = Fields(entity);
    GameWorld* const world = entity->world;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarGetDrawIndicator:
    {
        auto& indicator = *static_cast<BlockMessageDrawIndicator*>(message);
        indicator.drawsArrow = 1;
        indicator.position = entity->position;
        indicator.position.y += kIndicatorHeight;
        return;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        const auto& removed = *static_cast<const WorldMessageAvatarInserted*>(message);
        if (removed.object == own.wantedVehicle)
        {
            if (world->isTearingDown)
                own.wantedVehicle = nullptr;
            else
                SpawnWanted(entity, world);
        }
        else if (removed.object == object)
        {
            if (own.wantedVehicle && !own.wantedVehicle->removalLink.prev)
                Entity_RemoveWithChildren(own.wantedVehicle, 0);
            if (own.shapePhantom)
            {
                FreePhantom(removed.world, own.shapePhantom);
                own.shapePhantom = nullptr;
            }
            if (own.rockAction)
            {
                StopRocking(own, entity->rigidBody);
                LetGo(own);
            }
        }
        else if (removed.object == own.heldVehicle)
        {
            StopRocking(own, static_cast<Entity*>(removed.object)->rigidBody);
            LetGo(own);
        }
        break;
    }
    case kObjMsgSceneBegin:
        Entity_RegisterBoltHead(entity, 1, 1, 0, 0.0f, 0.0f, 0);
        if (own.levelShape)
        {
            if (const LevelShape* const shape = ShapeById(world->levelShapes, static_cast<uint16_t>(own.levelShape)))
            {
                Vec4 min;
                Vec4 max;
                LevelShape_GetAabb(shape, &min, &max);
                own.shapePhantom = NewPhantom(min, max);
                WorldPhysics_AddPhantom(&world->physics, own.shapePhantom, 0);
            }
        }
        SpawnWanted(entity, world);
        if (own.wantedVehicle)
        {
            own.wantedRotation = RotationFor(own.wantedVehicle);
            Entity_RemoveFromVisibleList(own.wantedVehicle);
        }
        EntityAvatarCPUGamePlayCreatorLocator_ShowEffects(entity, 0);
        break;
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = own.isHoldDone == 0;
        return;
    case kObjMsgBanjoBoltHeadActivated:
        EntityAvatarCPUGamePlayCreatorLocator_ToggleState(entity);
        break;
    case kMsgFullyInitialised:
        if (world->level->gameRef & own.challengeBits)
        {
            EntityAvatarCPUGamePlayCreatorLocator_SetActive(entity, 0);
            EntityAvatarCPUGamePlayCreatorLocator_ShowEffects(entity, 0);
            own.state = kStateChallengeOff;
        }
        break;
    case kMsgNotifyFinish:
        EntityAvatarCPUGamePlayCreatorLocator_SetActive(entity, 0);
        EntityAvatarCPUGamePlayCreatorLocator_ShowEffects(entity, 0);
        own.holdTimeLeft = own.holdTime;
        own.isHoldDone = 0;
        own.state = kStateOff;
        for (uint32_t slot = 0; slot < 2; ++slot)
        {
            if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
                HudIndicators_Remove(world->level->indicators.levelSet, player, object, nullptr);
        }
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82402F68
void EntityAvatarCPUGamePlayCreatorLocator_ToggleState(Entity* entity)
{
    EntityAvatarCPUGamePlayCreatorLocatorState& own = Fields(entity);
    switch (own.state)
    {
    case kStateOff:
    case kStateChallengeOff:
        EntityAvatarCPUGamePlayCreatorLocator_SetActive(entity, 1);
        EntityAvatarCPUGamePlayCreatorLocator_ShowEffects(entity, 1);
        own.state = own.state == kStateOff ? kStateOn : kStateLooking;
        Entity_RunCallouts(entity, kCalloutTurnedOn, nullptr);
        break;
    case kStateOn:
        EntityAvatarCPUGamePlayCreatorLocator_SetActive(entity, 0);
        EntityAvatarCPUGamePlayCreatorLocator_ShowEffects(entity, 0);
        own.holdTimeLeft = own.holdTime;
        own.isHoldDone = 0;
        own.state = kStateOff;
        Entity_RunCallouts(entity, kCalloutTurnedOff, nullptr);
        break;
    case kStateLooking:
        EntityAvatarCPUGamePlayCreatorLocator_SetActive(entity, 0);
        EntityAvatarCPUGamePlayCreatorLocator_ShowEffects(entity, 0);
        own.state = kStateChallengeOff;
        Entity_RunCallouts(entity, kCalloutTurnedOff, nullptr);
        break;
    default:
        break;
    }
}

// 0x82403050
void EntityAvatarCPUGamePlayCreatorLocator_SetActive(Entity* entity, int32_t active)
{
    EntityAvatarCPUGamePlayCreatorLocatorState& own = Fields(entity);
    if (own.isHologramShown == active)
        return;
    if (own.wantedVehicle)
    {
        if (active)
            Entity_ReturnToVisibleList(own.wantedVehicle);
        else
            Entity_RemoveFromVisibleList(own.wantedVehicle);
    }
    if (own.hologram)
    {
        own.isHologramShown = active;
        if (own.hologram->wantsShown != active)
        {
            own.hologram->wantsShown = active;
            LevelScript_RecordHologramShown(own.hologram);
        }
    }
}

// 0x824030D8
void EntityAvatarCPUGamePlayCreatorLocator_ShowEffects(Entity* entity, int32_t value)
{
    if (!HasEffects(entity))
        return;
    SetEffects(entity, kEffectLocator, value);
    ShowLocators(entity, kEnergyLocator, value != 0);
}
