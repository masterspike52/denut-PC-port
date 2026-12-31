#include <algorithm>
#include <cstdint>

#include "core/inline_array.h"
#include "game/actor_mind.h"
#include "game/avatar_callouts.h"
#include "game/avatar_effects.h"
#include "game/avatars_banjoland.h"
#include "game/avatars_banjoland_util.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/entity_strategy.h"
#include "game/game_callback3.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/player_camera.h"
#include "game/screen_effects.h"

using namespace banjoland;

namespace
{
constexpr int32_t kMsgBanjoSwitchActivate = 298; // objMsgId_Banjo_Switch_Activate

constexpr int32_t kStateDown = 0;
constexpr int32_t kStateRise = 1;
constexpr int32_t kStateSink = 2;
constexpr int32_t kStateAim = 3;
constexpr int32_t kStateSpit = 4;

constexpr int32_t kCalloutExplode = 77;          // avatarCalloutId_Explode
constexpr int32_t kCalloutFailure = 81;          // avatarCalloutId_Failure
constexpr int32_t kCalloutKnockDown = 187;       // avatarCalloutId_KnockDown
constexpr int32_t kCalloutKnockDownImpact = 188; // avatarCalloutId_KnockDownImpact
constexpr int32_t kCalloutSlide = 232;           // avatarCalloutId_Slide
constexpr int32_t kCalloutSuckedUp = 238;        // avatarCalloutId_SuckedUp

constexpr float kPi = 3.1415927f;
constexpr float kFlight = 20.0f;      // how far the speed is reckoned over
constexpr float kFlightEnd = 0.85f;   // what's spat is let go of after this much of the flight
constexpr float kFlightReach = 11.5f; // how far from the mouth it gets

EntityAvatarBanjolandTargetzanState& Targetzan(Entity* entity)
{
    return entity->banjolandTargetzan;
}

// Its step, 0 while the world holds any of groups 0 to 2.
float Step(const Entity* entity)
{
    const EntityGroupPauses& groups = entity->world->holds;
    for (int32_t i = 0; i < 3; ++i)
    {
        if (groups.holdCounts[i] || groups.releaseTimers[i] > 0.0f)
            return 0.0f;
    }
    return entity->frameTime;
}

void StopSound(Entity* entity)
{
    AudioEmitterHandle* const sound = &entity->soundSlots[4].handle;
    if (AudioEmitter_IsPlaying(sound))
        AudioEmitter_Release(sound, true, 0);
}

void StartDust(Entity* entity)
{
    const InlineArray& dust = Targetzan(entity).dusts;
    auto* const end = InlineArray_End<BanjolandTargetzanDust>(dust);
    for (auto* entry = InlineArray_Begin<BanjolandTargetzanDust>(dust); entry < end; ++entry)
    {
        if (entity->world)
            AvatarCallout_RunWithId(entity->callouts, kCalloutSlide, AvatarCallout_RunKeepingEffects, nullptr, entity,
                                 &entry->effects);
    }
}

void EndDust(Entity* entity)
{
    const InlineArray& dust = Targetzan(entity).dusts;
    auto* const end = InlineArray_End<BanjolandTargetzanDust>(dust);
    for (auto* entry = InlineArray_Begin<BanjolandTargetzanDust>(dust); entry < end; ++entry)
        CalloutEffects_Stop(entity, &entry->effects);
}

bool HasRoom(const EntityAvatarBanjolandTargetzanState& own)
{
    return own.spatEntities.count < own.maxSpitCount;
}

void SetTint(Entity* entity, uint32_t color)
{
    float tint[4];
    Color_UnpackArgb(color, tint);
    entity->colour = Vec4{tint[0], tint[1], tint[2], tint[3]};
    LevelScript_RecordColour(entity);
}
} // namespace

// 0x823F6888
void EntityAvatarBanjolandTargetzan_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarBanjolandTargetzanParams);
}

// 0x823F68A0
const ObjectClass* EntityAvatarBanjolandTargetzan_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarBanjolandTargetzan_GetSize;
        table.init = EntityAvatarBanjolandTargetzan_Init;
        table.destroy = EntityAvatarBanjolandTargetzan_Destroy;
        table.handleMessage = EntityAvatarBanjolandTargetzan_HandleMessage;
        table.step = EntityAvatarBanjolandTargetzan_Step;
        table.stepAfterPhysics = EntityAvatarBanjolandTargetzan_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x823F6930. The Xbox makes spatEntities's elements an entity's size, though only the pointer in each is used.
int32_t EntityAvatarBanjolandTargetzan_Init(Object* object, const ObjCreateParams* createParams)
{
    EntityAvatarBanjolandTargetzanState& own = Targetzan(AsEntity(object));
    const auto* const params = static_cast<const EntityAvatarBanjolandTargetzanParams*>(createParams);
    own.sinkTime = params->sinkTime;
    own.riseTime = params->riseTime;
    own.riseHeight = params->riseHeight;
    own.spitSpeed = params->spitSpeed;
    own.aimTime = params->aimTime;
    own.spitTime = params->spitTime;
    own.unkA8 = params->unk1DC;
    own.isSwitchedOn = 0;
    own.state = kStateDown;
    own.hasSaidOut = 0;
    own.maxSpitCount = params->maxSpitCount;
    own.flightTime = kFlight / params->spitSpeed;
    own.spitAsset = params->spitAsset;
    own.growingSpat = nullptr;
    own.mouthLocator = nullptr;
    own.wantsRise = 0;
    own.wasLookedAt = 0;
    own.isLookedAt = 0;
    InlineArray_Init(&own.dusts, sizeof(BanjolandTargetzanDust), 8, 0);
    InlineArray_Init(&own.spatEntities, sizeof(Entity*), 8, 0);
    return 1;
}

// 0x823F6A10
void EntityAvatarBanjolandTargetzan_Destroy(Object* object)
{
    EntityAvatarBanjolandTargetzanState& own = Targetzan(AsEntity(object));
    InlineArray_Free(&own.dusts);
    InlineArray_Free(&own.spatEntities);
}

// 0x823F6A48
void EntityAvatarBanjolandTargetzan_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarBanjolandTargetzanState& own = Targetzan(entity);
    const float step = Step(entity);
    own.stateTime += step;
    own.moveTimeLeft = std::max(own.moveTimeLeft - step, 0.0f);
    if (own.state == kStateDown && own.isSwitchedOn)
        own.wantsRise = 1;
    if (!own.awaitsChallengeStart)
    {
        auto* const end = InlineArray_End<BanjolandTargetzanDust>(own.dusts);
        for (auto* dust = InlineArray_Begin<BanjolandTargetzanDust>(own.dusts); dust < end; ++dust)
        {
            if (CalloutEffects_HasRunning(entity, &dust->effects))
                CalloutEffects_PlaceAlong(entity, &dust->effects, &dust->position, &dust->direction);
        }
    }
    // The camera looks at it the first time it rises, until it has spat.
    if (own.isLookedAt || (!own.wasLookedAt && own.state != kStateDown))
    {
        EntityAvatarBanjolandTargetzan_ForcePlayerCamera(entity);
        if (own.state == kStateSpit && own.stateTime > 1.0f)
        {
            own.wasLookedAt = 1;
            own.isLookedAt = 0;
        }
    }
    avatar_Step(entity, world);
}

// 0x823F6BD0
void EntityAvatarBanjolandTargetzan_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarBanjolandTargetzanState& own = Targetzan(entity);
    const float step = Step(entity);
    if (own.awaitsChallengeStart)
    {
        if (entity->rigidBody)
        {
            const Vec4 position = own.downPosition;
            hkpRigidBody_setPositionAndRotation(entity->rigidBody, &position, &own.startRotation);
        }
        own.state = kStateDown;
        own.moveTarget = own.downPosition;
    }
    if (own.wantsRise)
        EntityAvatarBanjolandTargetzan_SetState(entity, kStateRise, step);

    switch (own.state)
    {
    case kStateRise:
        if (entity->position.y >= own.upPosition.y - 0.1f && entity->velocity.y <= 0.1f && own.stateTime > own.riseTime)
            EntityAvatarBanjolandTargetzan_SetState(entity, kStateAim, step);
        break;
    case kStateSink:
        if (entity->position.y <= own.downPosition.y + 0.1f && own.stateTime > own.sinkTime)
            EntityAvatarBanjolandTargetzan_SetState(entity, kStateDown, step);
        break;
    case kStateAim:
        if (own.stateTime > own.aimTime)
        {
            own.wantsRise = 0;
            EntityAvatarBanjolandTargetzan_SpawnAtMouth(entity);
            StopSound(entity);
            own.stateTime = 0.0f;
            own.state = kStateSpit;
        }
        break;
    case kStateSpit:
        if (own.stateTime > own.spitTime)
        {
            EntityAvatarBanjolandTargetzan_SetState(entity, own.isSwitchedOn ? kStateAim : kStateSink, step);
        }
        else if (HasRoom(own))
        {
            if (Entity_GetModelValue(entity, 0) != 1)
                Entity_SetModelValue(entity, 0, 1, false);
        }
        else if (Entity_GetModelValue(entity, 0))
        {
            Entity_SetModelValue(entity, 0, 0, false);
        }
        break;
    default:
        break;
    }

    if (own.growingSpat)
        EntityAvatarBanjolandTargetzan_StepGrowingSpat(entity, step);

    const float done = own.moveDuration > 0.0f ? (own.moveDuration - own.moveTimeLeft) / own.moveDuration : 0.0f;
    const float eased = -(Math_PolynomialCos(done * kPi) * 0.5f - 0.5f);
    const Vec4 position = AddScaled(own.moveStart, Subtract(own.moveTarget, own.moveStart), eased);
    hkpKeyFrameUtility_applyHardKeyFrame(&position, &own.startRotation, InverseStep(step), entity->rigidBody);
    avatar_StepAfterPhysics(entity, world);
}

// 0x823F6F30
void EntityAvatarBanjolandTargetzan_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarBanjolandTargetzanState& own = Targetzan(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsertHavok:
        hkpRigidBody_SetMotionType(static_cast<HavokRigidBody*>(entity->rigidBody), 6, 1, 0);
        break;
    case kObjMsgSceneAvatarInserted:
    {
        avatar_HandleMessage(object, message);
        const void* const inserted = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (inserted == own.growingSpat)
        {
            // What it spat stays hidden until it's at the mouth.
            Entity* const spat = own.growingSpat;
            Hide(spat);
            ++spat->keyframedCount;
            own.spatRadius = spat->modelScale * spat->sphereRadius * spat->scaleZ;
        }
        else if (inserted == entity)
        {
            EntityAvatarBanjolandTargetzan_CollectDustLocators(entity);
        }
        return;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        Entity** const end = InlineArray_End<Entity*>(own.spatEntities);
        for (Entity** entry = InlineArray_Begin<Entity*>(own.spatEntities); entry < end; ++entry)
        {
            if (*entry == removed)
            {
                InlineArray_Remove(&own.spatEntities, entry);
                break;
            }
        }
        if (removed == own.growingSpat)
            own.growingSpat = nullptr;
        break;
    }
    case kObjMsgSceneBegin:
        own.upPosition = entity->position;
        own.upPosition.y += own.riseHeight;
        own.downPosition = entity->position;
        own.startRotation = entity->rotation;
        own.moveTarget = entity->position;
        own.moveStart = entity->position;
        if (!own.mouthLocator)
            own.mouthLocator = LocatorList_FindByName(&Model(entity)->effects, "mouthLocator");
        if (entity->rigidBody)
            HavokEntity_SetFilterInfoWord(entity->rigidBody, 3);
        break;
    case kMsgBanjoChallengeStart:
        own.spatEntities.count = 0;
        own.spatEntities.end = own.spatEntities.data;
        own.hasSaidOut = 0;
        own.wasLookedAt = 0;
        own.awaitsChallengeStart = 0;
        break;
    case kMsgBanjoChallengeFullyInitialised:
        own.awaitsChallengeStart = 1;
        break;
    case kMsgBanjoSwitchActivate:
        own.isSwitchedOn = static_cast<const WorldMessageSwitchActivate*>(message)->isOn;
        if (own.isSwitchedOn)
            own.wantsRise = 1;
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x823F7130
int32_t EntityAvatarBanjolandTargetzan_SetState(Entity* entity, uint32_t state, float dt)
{
    EntityAvatarBanjolandTargetzanState& own = Targetzan(entity);
    own.wantsRise = 0;
    switch (state)
    {
    case kStateDown:
        Entity_RunCallouts(entity, kCalloutKnockDownImpact, nullptr);
        EndDust(entity);
        StopSound(entity);
        break;
    case kStateRise:
        if (own.state != kStateDown)
            return 0;
        own.moveTimeLeft = own.riseTime;
        own.moveDuration = own.riseTime;
        own.moveTarget = own.upPosition;
        own.moveStart = entity->position;
        Entity_RunCallouts(entity, kCalloutSuckedUp, nullptr);
        if (!own.awaitsChallengeStart)
            StartDust(entity);
        break;
    case kStateSink:
    {
        Entity_SetModelValue(entity, 0, 0, false);
        const float time = own.awaitsChallengeStart ? std::max(0.01f, dt) : own.sinkTime;
        own.moveTimeLeft = time;
        own.moveDuration = time;
        own.moveTarget = own.downPosition;
        own.moveStart = entity->position;
        if (!own.awaitsChallengeStart)
        {
            Entity_RunCallouts(entity, kCalloutKnockDown, nullptr);
            StartDust(entity);
        }
        break;
    }
    case kStateAim:
        if (HasRoom(own))
            Entity_SetModelValue(entity, 0, 1, false);
        if (own.state != kStateSpit)
            Entity_RunCallouts(entity, kCalloutKnockDownImpact, nullptr);
        EndDust(entity);
        StopSound(entity);
        break;
    case kStateSpit:
        EntityAvatarBanjolandTargetzan_SpawnAtMouth(entity);
        StopSound(entity);
        break;
    default:
        StopSound(entity);
        break;
    }
    own.state = static_cast<int32_t>(state);
    own.stateTime = 0.0f;
    return 1;
}

// 0x823F73F0
void EntityAvatarBanjolandTargetzan_CollectDustLocators(Entity* entity)
{
    const float scale = entity->modelScale;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    const ModelInstanceEffects* const effects = &Model(entity)->effects;
    for (Effect* locator = LocatorList_FindByName(effects, "fixedDustLocator"); locator;
         locator = LocatorList_FindNextByName(effects, "fixedDustLocator", locator))
    {
        auto* const dust =
            static_cast<BanjolandTargetzanDust*>(InlineArray_PushZeroed(&Targetzan(entity).dusts));
        dust->locator = locator;
        locator->position = Scaled(locator->position, scale);
        locator->placedPosition = locator->position;
        dust->position = Add(Vector3_RotateByEuler(angles, locator->position), entity->position);
        dust->direction = Vector3_RotateByEuler(angles, locator->placedAxis);
    }
}

// 0x823F7508
int32_t EntityAvatarBanjolandTargetzan_GetMouthLocator(Entity* entity, Vec4* position, float* angles, Vec4* direction)
{
    EntityAvatarBanjolandTargetzanState& own = Targetzan(entity);
    if (!own.mouthLocator)
        own.mouthLocator = LocatorList_FindByName(&Model(entity)->effects, "mouthLocator");
    if (!own.mouthLocator)
        return 0;
    *position = own.mouthLocator->placedPosition;
    *direction = own.mouthLocator->placedAxis;
    Vector3_ToPitchYaw(&angles[0], &angles[1], *direction);
    angles[2] = 0.0f;
    return 1;
}

// 0x823F75E0
void EntityAvatarBanjolandTargetzan_SpawnAtMouth(Entity* entity)
{
    EntityAvatarBanjolandTargetzanState& own = Targetzan(entity);
    GameWorld* const world = entity->world;
    if (!HasRoom(own))
    {
        if (!own.hasSaidOut)
        {
            Entity_RunCallouts(entity, kCalloutFailure, nullptr);
            own.hasSaidOut = 1;
        }
        return;
    }

    own.hasSaidOut = 0;
    Vec4 position{};
    Vec4 direction{};
    float angles[3] = {0.0f, 0.0f, 0.0f};
    EntityAvatarBanjolandTargetzan_GetMouthLocator(entity, &position, angles, &direction);
    Entity_RunCallouts(entity, kCalloutExplode, nullptr);
    Entity* const spat = AsEntity(World_CreateObjectAt(world, &own.spitAsset, &position, angles, 1.0f, 0, 0, 0));
    own.growingSpat = spat;
    const int32_t id = world->level->gameRef;
    spat->leavingGameRef = id;
    spat->gameRef = static_cast<uint32_t>(id);
    int32_t index;
    uint8_t kind = 0;
    WorldChallenges_FindActOfLevel(&world->assetId, &index, &kind);
    if (entity->gameRef != static_cast<uint32_t>(id) || kind != 2)
        spat->typeBits = 0;
    if (!id)
        spat->typeBits |= 0x10000;
    *static_cast<Entity**>(InlineArray_Push(&own.spatEntities)) = spat;
}

// 0x823F76F8
void EntityAvatarBanjolandTargetzan_StepGrowingSpat(Entity* entity, float dt)
{
    EntityAvatarBanjolandTargetzanState& own = Targetzan(entity);
    Entity* const spat = own.growingSpat;
    if (!spat || own.spatRadius == 0.0f)
        return;
    if (own.spatRadius > 0.0f && own.spatScale == 0.0f)
    {
        own.spatScale = spat->scaleY;
        Unhide(spat);
    }

    const float done = std::clamp(own.stateTime / own.flightTime, 0.0f, 1.0f);
    if (own.state != kStateSpit || !(own.stateTime < own.flightTime * kFlightEnd))
    {
        SetTint(spat, 0xFFFFFFFF);
        LevelScript_RecordColour(spat);
        --spat->keyframedCount;
        Entity_SetScale(spat, own.spatScale, 0);
        own.spatRadius = 0.0f;
        own.growingSpat = nullptr;
        own.spatScale = 0.0f;
        return;
    }

    Vec4 position{};
    Vec4 direction{};
    float mouthAngles[3] = {0.0f, 0.0f, 0.0f};
    EntityAvatarBanjolandTargetzan_GetMouthLocator(entity, &position, mouthAngles, &direction);
    const float eased = Math_PolynomialSin(Math_Remap(done, 0.0f, 1.0f, 0.0f, 1.5707964f));
    // It rolls as far as its size has it go.
    const float radius = spat->modelScale * spat->sphereRadius * spat->scaleZ * spat->scaleX;
    const float angles[3] = {eased * 72.25663f / (radius * 6.2831855f), 0.0f, 0.0f};
    const Vec4 rotation = Quat_Multiply(entity->rotation, Quat_Normalize(Quat_FromEuler(angles)));
    if (spat->keyframedCount && spat->rigidBody)
    {
        const Vec4 target = AddScaled(position, direction, kFlightReach * eased);
        hkpKeyFrameUtility_applyHardKeyFrame(&target, &rotation, 1.0f / std::max(own.flightTime - own.stateTime, dt), spat->rigidBody);
    }

    float scale = std::min(2.0f / own.spatRadius, 1.0f);
    if (done > 0.7f)
        scale = Math_Remap(done, 0.7f, kFlightEnd, scale, own.spatScale);
    const float white = Math_Remap(done, 0.0f, 0.7f, 0.0f, 1.0f);
    SetTint(spat, ScreenEffects_LerpColor(0xFFFFFFFF, 0xFF, white));
    Entity_SetScale(spat, scale, 0);
}

// 0x823F7ED8
void EntityAvatarBanjolandTargetzan_ForcePlayerCamera(Entity* entity)
{
    if (!entity->linkedElementId)
        return;
    const LevelElement* const element = LevelElements_FindById(entity->world->elementLists, entity->linkedElementId);
    if (!element)
        return;
    Entity* const player = World_GetLocalPlayerActor(entity->world);
    if (!player || !player->camera)
        return;
    const float angles[3] = {-element->anglesAndScale[0], element->anglesAndScale[1] + kPi, element->anglesAndScale[2]};
    PlayerCamera* const camera = player->camera;
    camera->forcesPosition = 1;
    camera->forcesRotation = 1;
    camera->forcedPosition = Vec4{element->position[0], element->position[1], element->position[2], 0.0f};
    camera->forcedRotation = Quat_Normalize(Quat_FromEuler(angles));
}
