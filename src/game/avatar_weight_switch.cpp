#include "game/avatar_weight_switch.h"

#include <algorithm>

#include "core/math.h"
#include "game/avatar_callouts.h"
#include "game/avatars_banjoland.h"
#include "game/avatars_misc_util.h"
#include "game/body_actions.h"
#include "game/havok_constraints.h"
#include "game/hud_indicators.h"
#include "game/info_point_display.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/rope_ends.h"
#include "game/session.h"
#include "game/vehicle_block_messages.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kMsgGetDrawIndicator = 43; // objMsgId_Avatar_GetDrawIndicator
constexpr int32_t kMsgSwitchActivate = 298;  // objMsgId_Banjo_Switch_Activate

constexpr int32_t kCalloutSwitchOff = 247;
constexpr int32_t kCalloutSwitchOn = 248;
constexpr Vec4 kBoxMin = {-6.0f, -1.0f, -6.0f, 0.0f};
constexpr Vec4 kBoxMax = {6.0f, 7.0f, 6.0f, 0.0f};
constexpr uint32_t kPhantomFilter = 19;
constexpr uint32_t kBodyFilter = 65;
constexpr float kIndicatorHeight = 6.0f;
constexpr float kSettleTime = 5.0f; // how long its spring acts before it can be held down again

EntityAvatarWeightSwitchState& Fields(Entity* entity)
{
    return entity->weightSwitch;
}

ObjectHealthBadges* Badges(const GameWorld* world)
{
    return world->level->display->healthBadges;
}

// Lets the spring act again for a while when the switch stays down.
void Unlock(EntityAvatarWeightSwitchState& own)
{
    if (own.staysDown)
    {
        own.springAction->springActs = true;
        own.changeDelay = kSettleTime;
    }
}

// Tells whatever the switch works whether it's on.
void TellSwitch(const Entity* entity, uint8_t id, bool on)
{
    WorldMessageSwitchActivate message{};
    WorldMessage_Init(&message, kMsgSwitchActivate);
    message.switchId[0] = id;
    message.isOn = on;
    World_SendToObjects(entity->world, &message);
}

// Lets the platform slide along the switch's own up, held up by a spring as strong as the weight it takes.
void InsertHavok(Entity* entity)
{
    constexpr float kLeastLength = 0.001f;
    constexpr float kFriction = 0.01f;
    constexpr Vec4 kZero = {0.0f, 0.0f, 0.0f, 0.0f};
    constexpr Vec4 kUnitX = {1.0f, 0.0f, 0.0f, 0.0f};
    constexpr Vec4 kUnitZ = {0.0f, 0.0f, 1.0f, 0.0f};
    constexpr Vec4 kDownward = {0.0f, -1.0f, 0.0f, 0.0f};
    EntityAvatarWeightSwitchState& own = Fields(entity);
    GameWorld* const world = entity->world;
    WorldPhysics* const physics = &world->physics;
    void* const body = entity->rigidBody;

    const Vec4 axis = Quat_Rotate(own.placedRotation, kUnitY);
    Vec4 side = Vec3_Cross(axis, kUnitZ);
    if (Vec4_Length3(side) < kLeastLength)
        side = Vec3_Cross(axis, kUnitY);
    const float travel = own.travelDown + own.startHeight;
    own.slideConstraint = Constraint_CreatePrismatic(body, HavokWorld_FixedBody(physics->havokWorld), kZero,
                                           Vec4_AddScaled(own.placedPosition, axis, own.startHeight), kDownward,
                                           Vec4_Scaled(axis, -1.0f), kUnitX,
                                           Vec4_Scaled(side, 1.0f / Vec4_Length3(side)), 0.0f, travel, kFriction,
                                           kFriction, 0);
    hkpWorld_AddConstraint(physics->havokWorld, own.slideConstraint);

    own.springStrength = -(static_cast<float>(own.requiredWeight) * Vec4_Length3(world->gravity) / travel);
    own.springAction = NewAction<WeightPlatformAction>(body, own.slideConstraint, axis, own.springStrength, own.springDamping);
    AddAction(physics, own.springAction);
    HavokEntity_SetFilterInfo(body, kBodyFilter);
    hkpWorld_UpdateCollisionFilterOnEntity(physics->havokWorld, body, 0, 1);
    WorldPhysics_AddPhantom(physics, own.phantom, 0);
    EntityAvatarWeightSwitch_PlacePhantom(entity);
}
} // namespace

// 0x8242FB70
const ObjectClass* EntityAvatarWeightSwitch_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarWeightSwitch_GetSize;
        table.init = EntityAvatarWeightSwitch_Init;
        table.destroy = EntityAvatarWeightSwitch_Destroy;
        table.handleMessage = EntityAvatarWeightSwitch_HandleMessage;
        table.step = EntityAvatarWeightSwitch_Step;
        table.stepAfterPhysics = EntityAvatarWeightSwitch_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x8242FB58. The Xbox's own entity is 2976 bytes.
void EntityAvatarWeightSwitch_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarWeightSwitchParams);
}

// 0x8242FC00
int32_t EntityAvatarWeightSwitch_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarWeightSwitchState& own = Fields(entity);
    const auto& ownParams = *static_cast<const EntityAvatarWeightSwitchParams*>(params);
    own.requiredWeight = ownParams.requiredWeight;
    own.switchId = ownParams.switchId;
    own.modelValueSlot = ownParams.modelValueSlot;
    own.modelValue = ownParams.modelValue;
    own.unk08 = ownParams.unk1C8;
    own.unk0C = ownParams.unk1CC;
    own.unk58 = ownParams.unk1D0;
    own.unk60 = ownParams.unk1D4;
    own.minDownTime = ownParams.minDownTime;
    own.unk5C = ownParams.unk1DC;
    own.startHeight = ownParams.startHeight;
    own.travelDown = ownParams.travelDown;
    own.springDamping = ownParams.springDamping;
    own.sceneTime = 0.0f;
    own.unk1C = 0.0f;
    own.currentWeight = 0.0f;
    own.isHeavyEnough = 0;
    own.isPressed = 0;
    own.timeSinceChange = 0.0f;
    own.unk18 = 2;
    own.placedPosition = entity->position;
    own.placedRotation = entity->rotation;
    own.staysDown = ownParams.staysDown;
    own.placedAsset = ownParams.placedAsset;
    own.changeDelay = 2.5f;
    own.badge = ownParams.badge;
    own.indicatorType = HudIndicators_FindTypeByName(ownParams.indicatorName);
    own.phantomBounds[0] = kBoxMin;
    own.phantomBounds[1] = kBoxMax;
    own.phantom = NewPhantom(kBoxMin, kBoxMax, kPhantomFilter);
    return 1;
}

// 0x8242FDB0
void EntityAvatarWeightSwitch_Destroy(Object* object)
{
    EntityAvatarWeightSwitchState& own = Fields(AsEntity(object));
    if (own.slideConstraint)
    {
        HavokReferencedObject_RemoveReference(own.slideConstraint);
        own.slideConstraint = nullptr;
    }
    if (own.springAction)
    {
        HavokReferencedObject_RemoveReference(own.springAction);
        own.springAction = nullptr;
    }
    if (own.phantom)
    {
        hkReferencedObject_removeReference(own.phantom);
        own.phantom = nullptr;
    }
}

// 0x8242FE80
void EntityAvatarWeightSwitch_Step(Entity* entity, GameWorld* world)
{
    constexpr float kLeastShare = 0.2f;
    constexpr float kLeastTime = 0.5f;
    EntityAvatarWeightSwitchState& own = Fields(entity);
    Object* const object = reinterpret_cast<Object*>(entity);
    const float step = entity->frameTime;
    bool heavy = own.isHeavyEnough != 0;
    own.sceneTime += step;
    own.timeSinceChange += step;
    if (own.isChallengeRunning)
    {
        if (own.currentWeight / static_cast<float>(own.requiredWeight) <= kLeastShare || own.isPressed || own.isHeldDown)
        {
            if (own.hasBadge)
            {
                ObjectHealthBadges_Remove(Badges(world), object);
                own.hasBadge = 0;
            }
        }
        else if (!own.hasBadge)
        {
            ObjectHealthBadges_AddIconInAllViewports(Badges(world), object, &own.badge);
            own.hasBadge = 1;
        }
    }
    if (heavy)
    {
        own.heavyTime += step;
        if (own.heavyTime < kLeastTime)
            heavy = false;
    }
    else
    {
        own.heavyTime = 0.0f;
    }
    if (own.changeDelay <= 0.0f)
    {
        if (heavy)
        {
            if (!own.isPressed)
            {
                EntityAvatarWeightSwitch_OnButtonPressed(entity);
                own.timeSinceChange = 0.0f;
                own.isPressed = 1;
            }
            own.changeDelay = own.minDownTime;
        }
        else if (own.isPressed)
        {
            TellSwitch(entity, own.switchId, false);
            Entity_RunCallouts(entity, kCalloutSwitchOff, nullptr);
            own.timeSinceChange = 0.0f;
            own.isPressed = 0;
        }
    }
    if (own.changeDelay > 0.0f)
        own.changeDelay -= entity->frameTime;
    own.unk1C = std::max(own.unk1C - entity->frameTime, 0.0f);
    const int32_t contacts = entity->collisionInfo.contacts.count;
    if (contacts != own.lastContactCount)
        own.haveContactsChanged = 1;
    own.lastContactCount = contacts;
    avatar_Step(entity, world);
}

// 0x82430088
void EntityAvatarWeightSwitch_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    constexpr float kLeastPress = 0.1f;
    EntityAvatarWeightSwitchState& own = Fields(entity);
    if (own.phantom)
        EntityAvatarWeightSwitch_PlacePhantom(entity);
    if (own.springAction)
    {
        if (entity->rigidBody)
            hkpEntity_Activate(entity->rigidBody);
        own.currentWeight = 0.0f;
        if (-(own.springAction->offset / (own.startHeight + own.travelDown)) > kLeastPress && own.phantom)
        {
            for (int32_t i = 0; i < HavokPhantom_OverlapCount(own.phantom); ++i)
            {
                if (void* const body = HavokCollidable_Entity(HavokPhantom_OverlapCollidable(own.phantom, i)))
                    own.currentWeight += hkpRigidBody_getMass(HavokEntity_Motion(body));
            }
        }
        own.isHeavyEnough = own.currentWeight > static_cast<float>(own.requiredWeight);
        if ((own.isPressed && own.staysDown && own.changeDelay <= 0.0f) || (own.minDownTime > 0.0f && own.changeDelay >= 0.0f))
        {
            own.springAction->springActs = false;
            own.isHeldDown = 1;
        }
        else
        {
            own.springAction->springActs = true;
        }
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x82430228
void EntityAvatarWeightSwitch_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarWeightSwitchState& own = Fields(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgGetDrawIndicator:
    {
        auto* const indicator = static_cast<BlockMessageDrawIndicator*>(message);
        indicator->drawsArrow = !own.isPressed && !own.isHeldDown;
        indicator->position = entity->position;
        indicator->position.y += kIndicatorHeight;
        return;
    }
    case kObjMsgAvatarSceneInsertHavok:
        InsertHavok(entity);
        break;
    case kObjMsgSceneAvatarInserted:
    {
        ++entity->noCarryCount;
        avatar_HandleMessage(object, message);
        const auto* const inserted = static_cast<const WorldMessageAvatarInserted*>(message);
        if (inserted->object == entity && own.placedAsset)
        {
            const Vec4 position = entity->position;
            float angles[3];
            Entity_GetWorldAngles(entity, angles);
            own.placedEntity = AsEntity(World_CreateObjectAt(inserted->world, &own.placedAsset, &position, angles, 1.0f,
                                                      entity->gameRef, 0, 0));
        }
        return;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (removed == entity)
        {
            WorldPhysics* const physics = &entity->world->physics;
            int32_t result[4];
            hkpWorld_RemoveConstraint(result, physics->havokWorld, own.slideConstraint);
            WorldPhysics_RemoveAction(physics, own.springAction);
            WorldPhysics_RemovePhantom(physics, own.phantom, 0);
        }
        if (removed == own.placedEntity)
            own.placedEntity = nullptr;
        break;
    }
    case kObjMsgSceneBegin:
        if (own.modelValueSlot || own.modelValue)
            Entity_SetModelValue(entity, own.modelValueSlot, own.modelValue, false);
        break;
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = own.isPressed == 0;
        return;
    case kObjMsgObjectGetHealth:
        static_cast<WorldMessageHealth*>(message)->health = Clamp01(own.currentWeight / static_cast<float>(own.requiredWeight));
        return;
    case kObjMsgBanjoAvatarStickyBallCheckAttach:
        static_cast<WorldMessageStickyBallCheckAttach*>(message)->mayStick = 0;
        break;
    case kMsgFullyInitialised:
    {
        const auto game = static_cast<uint32_t>(entity->world->level->gameRef);
        if (game == entity->gameRef)
        {
            own.isChallengeRunning = 1;
            HudIndicators_Add(entity->world, entity->world->level->indicators.levelSet, g_session.players[0], object,
                              nullptr, own.indicatorType, 1, game, nullptr, false);
        }
        Unlock(own);
        break;
    }
    case kMsgNotifyFinish:
        if (own.isChallengeRunning)
        {
            own.isChallengeRunning = 0;
            HudIndicators_Remove(entity->world->level->indicators.levelSet, g_session.players[0], object, nullptr);
            if (own.hasBadge)
                ObjectHealthBadges_Remove(Badges(entity->world), object);
        }
        Unlock(own);
        own.isHeldDown = 0;
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82430938
void EntityAvatarWeightSwitch_OnButtonPressed(Entity* entity)
{
    constexpr const char* kPressedEffect = "buttonpressed";
    constexpr int32_t kEffectParameter = 5;
    const EntityAvatarWeightSwitchState& own = Fields(entity);
    const GameWorld* const world = entity->world;
    TellSwitch(entity, own.switchId, true);
    Entity_RunCallouts(entity, kCalloutSwitchOn, nullptr);
    if (!own.placedEntity || !own.placedEntity->model || !world->effectManager)
        return;
    const ModelInstanceEffects* const effects = &Model(own.placedEntity)->effects;
    for (EffectInstance* effect = LocatorList_FindInstanceByName(effects, kPressedEffect); effect;)
    {
        effect->SetParameter(kEffectParameter, 0);
        Effect_Activate(effect->ownerEffect);
        const Effect* const next = LocatorList_FindNextByName(effects, kPressedEffect, effect->ownerEffect);
        effect = next ? next->instance : nullptr;
    }
}

// 0x82430A28
void EntityAvatarWeightSwitch_PlacePhantom(Entity* entity)
{
    EntityAvatarWeightSwitchState& own = Fields(entity);
    own.phantomBounds[0] = Vec4_Add(kBoxMin, own.placedPosition);
    own.phantomBounds[1] = Vec4_Add(kBoxMax, own.placedPosition);
    hkpAabbPhantom_SetAabb(static_cast<HavokAabbPhantom*>(own.phantom), own.phantomBounds);
}
