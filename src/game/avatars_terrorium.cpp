#include "game/avatars_terrorium.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/inline_array.h"
#include "core/math.h"
#include "game/anim_layers.h"
#include "game/animation.h"
#include "game/avatar_callouts.h"
#include "game/avatar_projectile.h"
#include "game/avatars_banjoland.h"
#include "game/avatars_misc_util.h"
#include "game/body_actions.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/level_script.h"
#include "game/object_grid.h"
#include "game/replay_recorder.h"
#include "game/rope_ends.h"
#include "game/scene_control_common.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kMsgHitByActor = 40;       // objMsgId_Avatar_HitByActor
constexpr int32_t kMsgHitByVehicle = 183;    // objMsgId_Banjo_Avatar_HitByVehicle
constexpr int32_t kMsgSwitchActivate = 298;  // objMsgId_Banjo_Switch_Activate
constexpr int32_t kMsgChallengeStart = 247;  // objMsgId_Banjo_Challenge_Start

constexpr Vec4 kUnitZ = {0.0f, 0.0f, 1.0f, 0.0f};
constexpr uint8_t kAnySwitch = 0xFF;
constexpr int32_t kBoxKind = 4;
constexpr float kLeastMoveTime = 0.2f;
constexpr int32_t kCalloutButtonOut = 247;
constexpr int32_t kCalloutButtonIn = 248;

// A flower head's states.
constexpr uint32_t kFlowerClosed = 0;
constexpr uint32_t kFlowerWaiting = 1;
constexpr uint32_t kFlowerRustling = 2;
constexpr uint32_t kFlowerOpening = 3;
constexpr uint32_t kFlowerOpen = 4;

constexpr int32_t kCalloutBurst = 76;
constexpr int32_t kCalloutActive = 196;
constexpr uint8_t kMotionKeyframed = 6; // an hkpMotion's type

constexpr const char* kRotatorPart = "polySurface1";

// Whether slot 0's animation is over, or it has none.
bool AnimOver(const Entity* entity)
{
    const Animation* const animation = entity->animSlots ? entity->animSlots->slots[0]->animation : nullptr;
    return !animation || Animation_IsFinished(animation);
}

// Tells what the button made, or everything the switch works, whether it's in.
void TellSwitch(Entity* entity, bool in)
{
    const EntityAvatarTerroriumButtonState& own = entity->terroriumButton;
    WorldMessageSwitchActivate message{};
    WorldMessage_Init(&message, kMsgSwitchActivate);
    message.isOn = in;
    if (own.tellsOnlySpawned)
    {
        message.switchId[0] = kAnySwitch;
        if (own.spawned)
            SendTo(own.spawned, &message);
    }
    else
    {
        message.switchId[0] = own.switchId;
        World_SendToObjects(entity->world, &message);
    }
}
} // namespace

// 0x8242BE80
const ObjectClass* EntityAvatarTerroriumButton_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarTerroriumButton_GetSize;
        table.init = EntityAvatarTerroriumButton_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarTerroriumButton_HandleMessage;
        table.step = EntityAvatarTerroriumButton_Step;
        table.stepAfterPhysics = EntityAvatarTerroriumButton_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x8242BE68. The Xbox's own entity is 2848 bytes.
void EntityAvatarTerroriumButton_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarTerroriumButtonParams);
}

// 0x8242BF10
int32_t EntityAvatarTerroriumButton_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarTerroriumButtonState& own = entity->terroriumButton;
    const auto& ownParams = *static_cast<const EntityAvatarTerroriumButtonParams*>(params);
    own.spawnedAsset = ownParams.spawnedAsset;
    own.spawned = nullptr;
    own.switchId = ownParams.switchId;
    own.stayInTime = ownParams.stayInTime;
    own.timeIn = 0.0f;
    own.requiredPush = ownParams.requiredPush;
    own.pushAxis = Quat_Rotate(entity->rotation, kUnitZ);
    own.travel = ownParams.travel;
    own.pressedShare = 0.0f;
    own.wantedShare = 0.0f;
    own.outPosition = entity->position;
    own.tellsOnlySpawned = ownParams.tellsOnlySpawned;
    own.isHeldIn = 0;
    return 1;
}

// 0x8242C038
void EntityAvatarTerroriumButton_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarTerroriumButtonState& own = entity->terroriumButton;
    const float step = entity->frameTime;
    float push = 0.0f;
    const InlineArray& contacts = entity->collisionInfo.contacts;
    for (const auto* contact = InlineArray_Begin<CollisionContact>(contacts);
         contact < InlineArray_End<CollisionContact>(contacts); ++contact)
    {
        if (contact->approachSpeed > 0.0f)
        {
            const float along = std::fabs(Vec4_Dot3(own.pushAxis, contact->normal));
            push = std::max(push, along * static_cast<const Entity*>(contact->otherEntity)->mass * contact->approachSpeed);
        }
    }
    if (push > own.requiredPush)
    {
        own.wantedShare = 1.0f;
        own.timeIn = 0.0f;
    }
    if (own.wantedShare == 1.0f && own.pressedShare == 1.0f && !own.isHeldIn)
    {
        own.timeIn += step;
        if (own.timeIn > own.stayInTime)
            own.wantedShare = 0.0f;
    }
    ModelInstance_SetGlow(Model(entity), own.pressedShare, 0.0f, 1, 0);

    const float before = own.pressedShare;
    if (own.wantedShare != before)
    {
        own.pressedShare = Clamp01(own.wantedShare > before ? before + step : before - step);
        projectile::SetPosition(entity, Vec4_AddScaled(own.outPosition, own.pushAxis, own.travel * own.pressedShare));
        if (before == 1.0f)
        {
            if (own.spawned)
                TellSwitch(entity, false);
            Entity_RunCallouts(entity, kCalloutButtonOut, nullptr);
        }
        else if (own.pressedShare == 1.0f)
        {
            TellSwitch(entity, true);
            Entity_RunCallouts(entity, kCalloutButtonIn, nullptr);
        }
    }
    avatar_Step(entity, world);
}

// 0x8242C360
void EntityAvatarTerroriumButton_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    const EntityAvatarTerroriumButtonState& own = entity->terroriumButton;
    const float time = std::max(std::fabs(own.wantedShare - own.pressedShare), kLeastMoveTime);
    const Vec4 position = Vec4_AddScaled(own.outPosition, own.pushAxis, own.travel * own.wantedShare);
    const Vec4 rotation = entity->rotation;
    hkpKeyFrameUtility_applyHardKeyFrame(&position, &rotation, 1.0f / time, entity->rigidBody);
    avatar_StepAfterPhysics(entity, world);
}

// 0x8242C438
void EntityAvatarTerroriumButton_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarTerroriumButtonState& own = entity->terroriumButton;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgHitByActor:
    case kMsgHitByVehicle:
    case kVehicleMsgHitByDamageArea:
    case kVehicleMsgAvatarBeingPushed:
        own.timeIn = 0.0f;
        own.wantedShare = 1.0f;
        break;
    case kObjMsgAvatarSceneInsertHavok:
        if (entity->rigidBody)
            HavokEntity_SetContactCallbackDelay(entity->rigidBody, 5);
        ++entity->keyframedCount;
        avatar_UpdateKeyframedMotion(entity);
        break;
    case kObjMsgSceneAvatarInserted:
    {
        ++entity->noCarryCount;
        avatar_HandleMessage(object, message);
        const auto* const inserted = static_cast<const WorldMessageAvatarInserted*>(message);
        if (inserted->object == entity && own.spawnedAsset)
        {
            const Vec4 position = entity->position;
            float angles[3];
            Entity_GetWorldAngles(entity, angles);
            own.spawned = SpawnAt(inserted->world, &own.spawnedAsset, position, angles);
        }
        return;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (removed == own.spawned)
            own.spawned = nullptr;
        if (removed == entity && own.spawned)
        {
            Entity_RemoveWithChildren(own.spawned, 0);
            own.spawned = nullptr;
        }
        break;
    }
    case kObjMsgSceneBegin:
    {
        TargetShape shape;
        Entity_GetTargetShape(entity, &shape);
        TargetBox_Create(&entity->world->targets, entity, kBoxKind, 0, 0, &shape, 1, 4);
        break;
    }
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = 0;
        return;
    case kObjMsgObjectGetHealth:
        return;
    case kMsgChallengeStart:
        if (InChallenge(entity))
        {
            own.isHeldIn = 1;
            own.timeIn = 0.0f;
            own.wantedShare = 1.0f;
        }
        break;
    case kMsgNotifyFinish:
        if (InChallenge(entity))
        {
            own.isHeldIn = 0;
            own.wantedShare = 0.0f;
        }
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8242D6A0
const ObjectClass* EntityAvatarTerroriumFlowerHead_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarTerroriumFlowerHead_GetSize;
        table.init = EntityAvatarTerroriumFlowerHead_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarTerroriumFlowerHead_HandleMessage;
        table.step = EntityAvatarTerroriumFlowerHead_Step;
        table.stepAfterPhysics = EntityAvatarTerroriumFlowerHead_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// The Xbox's own entity is 2784 bytes; it shares EntityAvatarCPUFlubberSpongeSponge_GetSize, 0x8242D688.
void EntityAvatarTerroriumFlowerHead_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarTerroriumFlowerHeadParams);
}

// 0x8242D730
int32_t EntityAvatarTerroriumFlowerHead_Init(Object* object, const ObjCreateParams* params)
{
    constexpr float kRadiusScale = 2.5f;
    Entity* const entity = AsEntity(object);
    EntityAvatarTerroriumFlowerHeadState& own = entity->terroriumFlowerHead;
    own.state = kFlowerClosed;
    own.openDelay = static_cast<const EntityAvatarTerroriumFlowerHeadParams*>(params)->openDelay;
    own.awaitsOpening = 1;
    own.openDelayTime = 0.0f;
    entity->sphereRadius = entity->modelScale * entity->scaleZ * entity->sphereRadius * kRadiusScale;
    return 1;
}

// 0x8242D788
void EntityAvatarTerroriumFlowerHead_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarTerroriumFlowerHeadState& own = entity->terroriumFlowerHead;
    const float step = entity->frameTime;
    switch (own.state)
    {
    case kFlowerWaiting:
        own.openDelayTime += step;
        if (own.openDelayTime > own.openDelay)
        {
            EntityAvatarTerroriumFlowerHead_SetState(entity, kFlowerOpening);
        }
        else
        {
            own.rustleDelay -= step;
            if (own.rustleDelay <= 0.0f)
                EntityAvatarTerroriumFlowerHead_SetState(entity, kFlowerRustling);
        }
        break;
    case kFlowerRustling:
        own.openDelayTime += step;
        if (AnimOver(entity))
            EntityAvatarTerroriumFlowerHead_SetState(entity, kFlowerWaiting);
        break;
    case kFlowerOpening:
        if (AnimOver(entity))
            EntityAvatarTerroriumFlowerHead_SetState(entity, kFlowerOpen);
        break;
    default:
        break;
    }
    avatar_Step(entity, world);
}

// 0x8242DB08
void EntityAvatarTerroriumFlowerHead_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    avatar_StepAfterPhysics(entity, world);
    const bool closed = entity->terroriumFlowerHead.awaitsOpening != 0;
    if (entity->collidesCount)
    {
        if (!closed)
            --entity->collidesCount;
    }
    else if (closed)
    {
        entity->collidesCount = 1;
    }
}

// 0x8242DB68
void EntityAvatarTerroriumFlowerHead_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    avatar_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgBanjoAvatarStickyBallCheckAttach:
        static_cast<WorldMessageStickyBallCheckAttach*>(message)->mayStick = 0;
        break;
    case kMsgChallengeStart:
        if (InChallenge(entity))
            EntityAvatarTerroriumFlowerHead_SetState(entity, kFlowerWaiting);
        break;
    case kMsgNotifyFinish:
        if (InChallenge(entity))
            EntityAvatarTerroriumFlowerHead_SetState(entity, kFlowerClosed);
        break;
    default:
        break;
    }
}

// 0x8242D918
void EntityAvatarTerroriumFlowerHead_SetState(Entity* entity, uint32_t state)
{
    EntityAvatarTerroriumFlowerHeadState& own = entity->terroriumFlowerHead;
    const float gone = own.openDelayTime / own.openDelay;
    own.state = static_cast<int32_t>(state);
    switch (state)
    {
    case kFlowerWaiting:
        own.rustleDelay = scene_control::RandomBetween(2.0f - gone, 4.0f - gone * 2.5f);
        [[fallthrough]];
    case kFlowerClosed:
        Entity_PlayAnimByName(entity, "rustling", nullptr);
        Avatar_SetAnimLayerSpeed(entity, 0, 0.0f);
        own.awaitsOpening = 1;
        break;
    case kFlowerRustling:
        own.rustleDelay = scene_control::RandomBetween(gone * 0.5f + 0.5f, gone + 1.0f);
        Entity_PlayAnimByName(entity, "rustling", nullptr);
        Avatar_SetAnimLayerSpeed(entity, 0, 1.0f);
        break;
    case kFlowerOpening:
        Avatar_SetAnimLayerSpeed(entity, 0, 1.0f);
        Entity_PlayAnimByName(entity, "opening", nullptr);
        break;
    case kFlowerOpen:
        Avatar_SetAnimLayerSpeed(entity, 0, 1.0f);
        Entity_PlayAnimByName(entity, "open", nullptr);
        own.awaitsOpening = 0;
        break;
    default:
        break;
    }
}

// 0x8242DC58
const ObjectClass* EntityAvatarTerroriumFungusBall_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarTerroriumFungusBall_GetSize;
        table.init = EntityAvatarTerroriumFungusBall_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarTerroriumFungusBall_HandleMessage;
        table.step = EntityAvatarTerroriumFungusBall_Step;
        table.stepAfterPhysics = EntityAvatarTerroriumFungusBall_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x8242DC40. The Xbox's own entity is 2896 bytes.
void EntityAvatarTerroriumFungusBall_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarTerroriumFungusBallParams);
}

// 0x8242DCE8
int32_t EntityAvatarTerroriumFungusBall_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarTerroriumFungusBallState& own = entity->terroriumFungusBall;
    const auto& ownParams = *static_cast<const EntityAvatarTerroriumFungusBallParams*>(params);
    own.startHeight = entity->position.y;
    own.burstHeight = ownParams.burstHeight;
    own.maxAddedMass = ownParams.maxAddedMass;
    own.maxMassHeight = ownParams.maxMassHeight;
    own.initialMass = -1.0f;
    own.unk18 = ownParams.unk1C4;
    own.unk1C = ownParams.unk1C8;
    own.isActive = ownParams.startsActive;
    Entity_SetModelValue(entity, 1, own.isActive != 0, false);
    return 1;
}

// 0x8242DD78
void EntityAvatarTerroriumFungusBall_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarTerroriumFungusBallState& own = entity->terroriumFungusBall;
    if (own.isActive)
    {
        const float height = entity->position.y;
        CalloutEffects_MoveToEntity(entity, &own.effects);
        if (height > own.startHeight + own.burstHeight)
        {
            Entity_RunCallouts(entity, kCalloutBurst, nullptr);
            Entity_RemoveWithChildren(entity, 0);
        }
    }
    avatar_Step(entity, world);
}

// 0x8242DE10
void EntityAvatarTerroriumFungusBall_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarTerroriumFungusBallState& own = entity->terroriumFungusBall;
    void* const body = entity->rigidBody;
    if (own.initialMass < 0.0f)
        own.initialMass = hkpRigidBody_getMass(HavokEntity_Motion(body));
    if (HavokEntity_MotionType(body) != kMotionKeyframed)
    {
        const float height = std::min(std::max(entity->position.y - own.startHeight, 0.0f), own.maxMassHeight);
        entity->mass = Math_Remap(height, 0.0f, own.maxMassHeight, 0.0f, own.maxAddedMass) + own.initialMass;
        hkpRigidBody_setMass(body, entity->mass);
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x8242DEC8
void EntityAvatarTerroriumFungusBall_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarTerroriumFungusBallState& own = entity->terroriumFungusBall;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsertHavok:
        if (entity->rigidBody)
            HavokEntity_SetContactCallbackDelay(entity->rigidBody, 5);
        break;
    case kObjMsgSceneBegin:
        if (own.isActive)
            StartEffects(entity, kCalloutActive, &own.effects);
        break;
    case kObjMsgSceneEnd:
        CalloutEffects_Stop(entity, &own.effects);
        break;
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = 0;
        return;
    case kObjMsgObjectGetHealth:
        static_cast<WorldMessageHealth*>(message)->health = 1.0f;
        return;
    case kMsgFullyInitialised:
        if (!own.isActive && InChallenge(entity))
        {
            own.isActive = 1;
            Entity_SetModelValue(entity, 1, 1, false);
            StartEffects(entity, kCalloutActive, &own.effects);
        }
        break;
    case kMsgNotifyFinish:
        own.isActive = 0;
        Entity_SetModelValue(entity, 1, 0, false);
        CalloutEffects_Stop(entity, &own.effects);
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8242E040
const ObjectClass* EntityAvatarTerroriumLiquidSquirter_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarTerroriumLiquidSquirter_GetSize;
        table.init = EntityAvatarTerroriumLiquidSquirter_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarTerroriumLiquidSquirter_HandleMessage;
        table.step = EntityAvatarTerroriumLiquidSquirter_Step;
        return table;
    }();
    return &objectClass;
}

// 0x8242E028. The Xbox's own entity is 2880 bytes.
void EntityAvatarTerroriumLiquidSquirter_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarTerroriumLiquidSquirterParams);
}

// 0x8242E0D0
int32_t EntityAvatarTerroriumLiquidSquirter_Init(Object* object, const ObjCreateParams* params)
{
    EntityAvatarTerroriumLiquidSquirterState& own = AsEntity(object)->terroriumLiquidSquirter;
    const auto& ownParams = *static_cast<const EntityAvatarTerroriumLiquidSquirterParams*>(params);
    own.unk24 = 0;
    own.unk00 = ownParams.projectileAsset;
    own.switchId = ownParams.switchId;
    own.isOn = 0;
    own.unk14 = 0;
    std::memcpy(own.unk28, ownParams.unk1C4, sizeof(own.unk28));
    return 1;
}

// 0x8242E128
void EntityAvatarTerroriumLiquidSquirter_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarTerroriumLiquidSquirterState& own = entity->terroriumLiquidSquirter;
    const ModelInstanceEffects* const effects = &Model(entity)->effects;
    if (!own.liquidLocator)
        own.liquidLocator = LocatorList_FindByName(effects, "liquidEffect");
    if (!own.hitsLocator)
        own.hitsLocator = LocatorList_FindByName(effects, "waterLocatorHits");
    own.onTime = own.isOn ? entity->frameTime + own.onTime : 0.0f;
    for (Effect* const locator : {own.liquidLocator, own.hitsLocator})
    {
        if (!locator)
            continue;
        if (own.isOn)
            Effect_Activate(locator);
        else
            Effect_Deactivate(locator);
    }
    avatar_Step(entity, world);
}

// 0x8242E218
void EntityAvatarTerroriumLiquidSquirter_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarTerroriumLiquidSquirterState& own = entity->terroriumLiquidSquirter;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsertHavok:
        if (entity->rigidBody)
            HavokEntity_SetContactCallbackDelay(entity->rigidBody, 5);
        break;
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = 0;
        return;
    case kObjMsgObjectGetHealth:
        static_cast<WorldMessageHealth*>(message)->health = 1.0f;
        return;
    case kMsgSwitchActivate:
    {
        const auto* const activate = static_cast<const WorldMessageSwitchActivate*>(message);
        if (activate->switchId[0] == own.switchId || activate->switchId[0] == kAnySwitch)
            own.isOn = activate->isOn;
        break;
    }
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8242E2B0
const ObjectClass* EntityAvatarTerroriumMudMonster_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarTerroriumMudMonster_GetSize;
        table.init = EntityAvatarTerroriumMudMonster_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarTerroriumMudMonster_HandleMessage;
        table.step = EntityAvatarTerroriumMudMonster_Step;
        table.stepAfterPhysics = EntityAvatarTerroriumMudMonster_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x8242E298. The Xbox's own entity is 2896 bytes.
void EntityAvatarTerroriumMudMonster_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarTerroriumMudMonsterParams);
}

// 0x8242E340
int32_t EntityAvatarTerroriumMudMonster_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarTerroriumMudMonsterState& own = entity->terroriumMudMonster;
    const auto& own1FC = *static_cast<const EntityAvatarTerroriumMudMonsterParams*>(params);
    own.landAnimation = own1FC.landAnimation;
    own.waterAnimation = own1FC.waterAnimation;
    entity->radiusScale *= 2.0f;
    return 1;
}

// 0x8242E378
void EntityAvatarTerroriumMudMonster_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarBall_Step(entity, world);
}

// 0x8242E380
void EntityAvatarTerroriumMudMonster_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarTerroriumMudMonsterState& own = entity->terroriumMudMonster;
    const int32_t inWater = entity->isPartlySubmerged || entity->isProbeInWater;
    if (inWater != own.isInWater)
    {
        own.isInWater = inWater;
        avatar_PlayLoopedAnim(entity, inWater ? &own.waterAnimation : &own.landAnimation, nullptr);
    }
    EntityAvatarBall_StepAfterPhysics(entity, world);
}

// 0x8242E410
void EntityAvatarTerroriumMudMonster_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarTerroriumMudMonsterState& own = entity->terroriumMudMonster;
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneBegin)
    {
        own.isInWater = 0;
        avatar_PlayLoopedAnim(entity, &own.landAnimation, nullptr);
    }
    else if (type == kObjMsgObjectGetInteractState)
    {
        static_cast<WorldMessageInteractState*>(message)->state = own.isInWater == 0;
        return;
    }
    EntityAvatarBall_HandleMessage(object, message);
}

// 0x8242E4A8
const ObjectClass* EntityAvatarTerroriumRotator_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarTerroriumRotator_GetSize;
        table.init = EntityAvatarTerroriumRotator_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarTerroriumRotator_HandleMessage;
        table.stepAfterPhysics = EntityAvatarTerroriumRotator_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x8242E490. The Xbox's own entity is 2768 bytes.
void EntityAvatarTerroriumRotator_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarTerroriumRotatorParams);
}

// 0x8242E538
int32_t EntityAvatarTerroriumRotator_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    entity->terroriumRotator.turnSpeed = static_cast<const EntityAvatarTerroriumRotatorParams*>(params)->turnSpeed;
    entity->drawFlags |= 2;
    return 1;
}

// 0x8242E558
void EntityAvatarTerroriumRotator_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    const MovingPart* const part = entity->terroriumRotator.turnedPart;
    if (part && part->body)
        hkpEntity_Activate(part->body);
    avatar_StepAfterPhysics(entity, world);
}

// 0x8242E5B0
void EntityAvatarTerroriumRotator_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarTerroriumRotatorState& own = entity->terroriumRotator;
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneAvatarRemoved &&
        static_cast<const WorldMessageAvatarInserted*>(message)->object == entity && own.turnAction)
    {
        if (HavokAction_World(own.turnAction))
        {
            WorldPhysics_RemoveAction(&entity->world->physics, own.turnAction);
            hkpArrayAction_RemoveEntity(own.turnAction, avatar_FindPhysicsPartsByName(entity, kRotatorPart, nullptr)->body);
        }
        HavokReferencedObject_RemoveReference(own.turnAction);
        own.turnAction = nullptr;
    }
    avatar_HandleMessage(object, message);
    if (type == kObjMsgSceneBegin)
    {
        own.turnedPart = avatar_FindPhysicsPartsByName(entity, kRotatorPart, nullptr);
        void* const body = own.turnedPart->body;
        void* const hinge = HavokConstraint_Data(hkpEntity_GetConstraint(body, 0));
        own.turnAction = NewAction<RotateAction>(static_cast<HavokReferencedObject*>(hinge));
        own.turnAction->speed = own.turnSpeed;
        hkpArrayAction_AddEntity(own.turnAction, body);
        AddAction(&entity->world->physics, own.turnAction);
        ++entity->noCarryCount;
    }
    else if (type == kObjMsgBanjoAvatarStickyBallCheckAttach)
    {
        static_cast<WorldMessageStickyBallCheckAttach*>(message)->mayStick = 0;
    }
}
