#include <algorithm>
#include <bit>

#include "core/inline_array.h"
#include "core/math.h"
#include "game/actor_mind.h"
#include "game/avatar_callouts.h"
#include "game/avatar_projectile.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_nutty_acres.h"
#include "game/avatars_terrorium.h"
#include "game/body_actions.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/props.h"
#include "game/replay_recorder.h"
#include "game/vehicle_block_class.h"
#include "game/world_query.h"

using namespace avatars_misc;

// The Terrorium's floatberry seed, declared in avatars_terrorium.h.

namespace
{
constexpr int32_t kMsgCarryActionAdded = 7;  // objMsgId_Avatar_CarryActionAdded
constexpr int32_t kMsgChallengeStart = 247; // objMsgId_Banjo_Challenge_Start

// Its states: at rest, changing with heat, and done.
constexpr int32_t kSeedRests = 0;
constexpr int32_t kSeedChanges = 1;
constexpr int32_t kSeedDone = 2;

constexpr const char* kHazeLocator = "heatHazeLocator";
constexpr int32_t kCalloutChanged = 76;
constexpr int32_t kCalloutChanging = 80;
constexpr int32_t kCalloutHot = 196;
constexpr int32_t kChangingSound = 4;

constexpr float kLeastStep = 0.01f;
constexpr float kMostWhileCold = 0.4f; // of tintWeight
constexpr float kMostLift = 2.0f;
constexpr float kLiftAtRest = 0.0f; // flt_82E295C0, which nothing writes
constexpr uint32_t kFloorLayers = 2;
constexpr int32_t kTagNotRiddenOn = 9;
constexpr uint8_t kMotionKeyframed = 6; // an hkpMotion's types
constexpr uint8_t kMotionFixed = 7;

EntityAvatarTerroriumFloatberrySeedState& Fields(Entity* entity)
{
    return entity->terroriumFloatberrySeed;
}

HavokReferencedObject* NewShape(void* memory, int32_t size)
{
    auto* const shape = static_cast<HavokReferencedObject*>(memory);
    shape->memSizeAndFlags = static_cast<uint16_t>(size);
    return shape;
}

// Gives the body a sphere of the radius, moved from its middle.
void SetSphere(void* body, float radius, const Vec4& offset)
{
    constexpr int32_t kSphereSize = 32;
    constexpr int32_t kTranslateShapeSize = 48;
    constexpr int32_t kShapeMemoryClass = 39;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kSphereSize, kShapeMemoryClass);
    hkpSphereShape_ctor(static_cast<HavokSphereShape*>(memory), radius);
    HavokReferencedObject* const sphere = NewShape(memory, kSphereSize);
    void* const memory2 = hkThreadMemory_allocateChunk(t_havokThreadMemory, kTranslateShapeSize, kShapeMemoryClass);
    HavokReferencedObject* const moved =
        NewShape(hkpConvexTranslateShape_ctor(memory2, sphere, &offset), kTranslateShapeSize);
    HavokReferencedObject_RemoveReference(sphere);
    HavokRigidBody_SetShape(body, moved);
    HavokReferencedObject_RemoveReference(moved);
}

void DropAction(Entity* entity, GameWorld* world)
{
    EntityAvatarTerroriumFloatberrySeedState& own = Fields(entity);
    WorldPhysics_RemoveAction(&world->physics, own.floatAction);
    HavokReferencedObject_RemoveReference(own.floatAction);
    own.floatAction = nullptr;
}

// Lifts it by its weight and more the nearer it is to the floor, and has it go along with what it's over.
void Float(Entity* entity, GameWorld* world, const void* body)
{
    EntityAvatarTerroriumFloatberrySeedState& own = Fields(entity);
    const float height = own.floatHeight;
    own.floatAction->targetVelocity = {0.0f, 0.0f, 0.0f, 0.0f};
    const Vec4 from = HavokEntity_CenterOfMass(body);
    Vec4 to = from;
    to.y -= height * 2.0f + own.currentRadius;
    float above = height * 2.0f;
    {
        projectile::Query query(world);
        query.Ignore(entity);
        query.entry->collisionLayers = kFloorLayers;
        if (WorldQuery_CastRay(query.entry, &from, &to, 0xFFFFFFFF, 0, 0))
        {
            above = from.y - to.y - own.currentRadius;
            const CastHit& hit = query.First(0);
            const auto* const object = static_cast<const Object*>(hit.entity);
            if (object && object->tag != kTagNotRiddenOn)
            {
                const uint8_t motion = HavokEntity_MotionType(hit.body);
                if (motion != kMotionFixed && motion != kMotionKeyframed)
                    own.floatAction->targetVelocity = HavokRigidBody_LinearVelocity(hit.body);
            }
        }
    }
    above = std::min(above, from.y - own.floatHeightRange + height);
    const float part = std::clamp(above / height, 0.0f, kMostLift);
    own.floatAction->lift = part >= 1.0f ? (part - 1.0f) * (kLiftAtRest - 1.0f) + 1.0f : part * -0.25f + 1.25f;
}
} // namespace

// 0x8242C688
const ObjectClass* EntityAvatarTerroriumFloatberrySeed_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarTerroriumFloatberrySeed_GetSize;
        table.init = EntityAvatarTerroriumFloatberrySeed_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarTerroriumFloatberrySeed_HandleMessage;
        table.step = EntityAvatarTerroriumFloatberrySeed_Step;
        table.stepAfterPhysics = EntityAvatarTerroriumFloatberrySeed_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x8242C670. The Xbox's own entity is 3184 bytes.
void EntityAvatarTerroriumFloatberrySeed_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarTerroriumFloatberrySeedParams);
}

// 0x8242C718. tintWeight goes by heat.isHot before that is set, so it always starts at 1.
int32_t EntityAvatarTerroriumFloatberrySeed_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarTerroriumFloatberrySeedState& own = Fields(entity);
    const auto& ownParams = *static_cast<const EntityAvatarTerroriumFloatberrySeedParams*>(params);
    own.state = ownParams.initialState;
    own.unk64 = 0;
    own.tintWeight = own.heat.isHot ? 0.0f : 1.0f;
    own.unk68 = ownParams.hotColour;
    own.unk6C = ownParams.unk1E8;
    own.unk70 = ownParams.coldColour;
    own.unk74 = ownParams.glowStrength;
    own.unk84 = ownParams.pulseTime;
    own.endsWhenCold = ownParams.endsWhenCold;
    own.isDoneWhenHot = ownParams.isDoneWhenHot;
    own.timeSinceChange = 0.0f;
    own.staysOnceCollected = ownParams.staysOnceCollected;
    own.wasCollected = 0;
    own.burnOutTime = ownParams.burnOutTime;
    own.selfHeatTime = ownParams.selfHeatTime;
    own.floatHeight = ownParams.floatHeight;
    own.floatAction = nullptr;
    own.floatHeightRange = ownParams.floatHeightRange;
    own.coldScale = ownParams.coldScale;
    own.hotScale = ownParams.hotScale;
    own.baseRadius = entity->modelScale * entity->sphereRadius * entity->scaleZ;
    own.currentRadius = own.baseRadius;
    own.isHeld = 0;
    own.freeingDamage = ownParams.freeingDamage;
    if (own.state >= kSeedRests && own.state <= kSeedDone)
        Entity_SetModelValue(entity, 1, static_cast<uint8_t>(own.state), false);

    HeatState& heat = own.heat;
    heat.owner = entity;
    heat.isHot = ownParams.startsHot;
    heat.isChanging = 0;
    heat.isInFlames = 0;
    heat.breathHitTimeLeft = 0.0f;
    heat.liquidHitTimeLeft = 0.0f;
    heat.probeRadius = own.baseRadius;
    heat.depthShare = 0.5f;
    heat.startsHot = ownParams.startsHot;
    heat.breathChangeTime = ownParams.breathChangeTime;
    heat.flamesChangeTime = ownParams.flamesChangeTime;
    heat.selfHeatTime = ownParams.selfHeatTime;
    heat.liquidHitChangeTime = ownParams.liquidHitChangeTime;
    heat.waterChangeTime = ownParams.waterChangeTime;
    heat.freezeChangeTime = 0.0f;
    heat.burnOutTime = ownParams.burnOutTime;
    heat.recoverTime = ownParams.recoverTime;
    heat.wasHitByLiquid = 0;
    heat.hasChangedOver = 0;
    heat.breathDamageRow = -1;
    heat.liquidDamageRow = -1;
    return 1;
}

// 0x8242C8E0
void EntityAvatarTerroriumFloatberrySeed_StepHeat(Entity* entity)
{
    EntityAvatarTerroriumFloatberrySeedState& own = Fields(entity);
    const float step = Entity_GetUnpausedFrameTime(entity);
    const bool wasHot = own.heat.isHot != 0;
    const Vec4 position = entity->position;
    if (!own.staysOnceCollected || !own.wasCollected)
        HeatState_Step(&own.heat, entity->world, &position, entity);

    if (wasHot)
    {
        if (own.heat.isChanging)
        {
            StartEffectsOnce(entity, kCalloutChanging, &own.changingEffects);
        }
        else
        {
            StopSound(entity, kChangingSound);
            CalloutEffects_Stop(entity, &own.changingEffects);
        }
        CalloutEffects_MoveToEntity(entity, &own.changingEffects);
        CalloutEffects_MoveToEntity(entity, &own.fireEffects);
    }
    else
    {
        for (const int32_t sound : {kChangingSound, 7, 8})
            StopSound(entity, sound);
        CalloutEffects_Stop(entity, &own.changingEffects);
    }
    if (own.heat.hasChangedOver)
        EntityAvatarTerroriumFloatberrySeed_OnHeatChanged(entity);

    const bool hot = own.heat.isHot != 0;
    if (hot)
    {
        own.tintWeight += step;
    }
    else
    {
        own.tintWeight -= step * 0.5f;
        if (own.heat.breathHitTimeLeft > 0.0f || own.heat.isInFlames)
        {
            if (own.tintWeight <= kMostWhileCold)
                own.tintWeight += step;
            else
                own.tintWeight = kMostWhileCold;
        }
    }
    own.tintWeight = Clamp01(own.tintWeight);
    own.timeSinceChange += step;
    if (!hot && CalloutEffects_HasRunning(entity, &own.fireEffects))
        CalloutEffects_Stop(entity, &own.fireEffects);
}

// 0x8242CB90
void EntityAvatarTerroriumFloatberrySeed_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarTerroriumFloatberrySeedState& own = Fields(entity);
    if (own.freeingDamage > 0.0f)
    {
        float hardest = 0.0f;
        const int32_t column = CollisionDamageTable_FindColumn(&world->collisionEffects, "default_props");
        if (Entity_SumContactDamage(entity, column, 0.0f, &hardest) > own.freeingDamage)
            own.freeingDamage = 0.0f;
    }
    if (own.state == kSeedChanges)
        EntityAvatarTerroriumFloatberrySeed_StepHeat(entity);
    avatar_Step(entity, world);
}

// 0x8242CC38
void EntityAvatarTerroriumFloatberrySeed_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarTerroriumFloatberrySeedState& own = Fields(entity);
    void* const body = entity->rigidBody;
    const Vec4 position = entity->position;
    if (own.freeingDamage == 0.0f)
    {
        if (own.isHeld)
        {
            own.isHeld = 0;
            --entity->keyframedCount;
        }
    }
    else if (!own.isHeld)
    {
        own.isHeld = 1;
        ++entity->keyframedCount;
        const Vec4 rotation = entity->rotation;
        const float step = std::max(Entity_GetUnpausedFrameTime(entity), kLeastStep);
        hkpKeyFrameUtility_applyHardKeyFrame(&position, &rotation, 1.0f / step, body);
    }

    const float ripe = own.heat.isHot ? 1.0f - own.heat.changeProgress : own.heat.changeProgress;
    const float scale = Math_Remap(ripe, 0.0f, 1.0f, own.coldScale, own.hotScale);
    Entity_SetScale(entity, scale, 0);
    const float radius = own.baseRadius * scale;
    if (radius != own.currentRadius)
    {
        own.currentRadius = radius;
        SetSphere(body, radius, Vec4_Scaled(own.bodyCentre, radius / own.baseRadius));
    }
    if (!own.staysOnceCollected || !own.wasCollected)
        HeatState_ProbeSurfaces(&own.heat, world, &position, entity, position);

    if (own.floatHeight > 0.0f && !own.heat.isHot)
    {
        if (!own.floatAction)
        {
            own.floatAction = NewAction<HoverAction>(body, static_cast<void*>(world));
            AddAction(&world->physics, own.floatAction);
            own.floatAction->lift = 0.0f;
            hkpRigidBody_SetDeactivatorType(body, 1);
            hkpEntity_Activate(body);
        }
        own.floatAction->bobs = 1;
        Float(entity, world, body);
    }
    else if (own.floatAction)
    {
        DropAction(entity, world);
        hkpRigidBody_SetDeactivatorType(body, 2);
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x8242D170
void EntityAvatarTerroriumFloatberrySeed_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarTerroriumFloatberrySeedState& own = Fields(entity);
    const bool hot = own.heat.isHot != 0;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgCarryActionAdded:
        own.freeingDamage = 0.0f;
        break;
    case kObjMsgAvatarSceneInsertHavok:
        if (entity->rigidBody)
        {
            HavokEntity_SetContactCallbackDelay(entity->rigidBody, 5);
            entity->bodyFlags |= 0x100;
            own.bodyCentre = HavokRigidBody_CenterOfMassLocal(entity->rigidBody);
        }
        break;
    case kObjMsgAvatarHitByLiquid:
        own.heat.wasHitByLiquid = 1;
        break;
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == entity && own.floatAction)
            DropAction(entity, entity->world);
        break;
    case kObjMsgSceneBegin:
        if (!entity->world->level->gameId)
            StartEffects(entity, kCalloutHot, &own.fireEffects);
        EntityAvatarTerroriumFloatberrySeed_SetUpHeatHaze(entity);
        break;
    case kObjMsgSceneEnd:
        CalloutEffects_Stop(entity, &own.fireEffects);
        break;
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = !hot;
        return;
    case kObjMsgObjectGetHealth:
    {
        float health = hot ? own.heat.changeProgress : 1.0f - own.heat.changeProgress;
        if (own.state == kSeedDone)
            health = -1.0f;
        static_cast<WorldMessageHealth*>(message)->health = health;
        return;
    }
    case kMsgChallengeStart:
        if (InChallenge(entity))
        {
            if (hot)
                StartEffectsOnce(entity, kCalloutHot, &own.fireEffects);
            if (own.state == kSeedRests)
            {
                own.state = kSeedChanges;
                Entity_SetModelValue(entity, 1, 1, false);
            }
        }
        break;
    case kMsgNotifyFinish:
        if (InChallenge(entity))
            own.state = kSeedRests;
        break;
    case kObjMsgBanjoChallengeCollectedObject:
        if (InChallenge(entity) &&
            reinterpret_cast<Entity*>(static_cast<const WorldMessageCollectedObject*>(message)->object) == entity)
        {
            own.state = kSeedRests;
            own.wasCollected = 1;
        }
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8242D450
void EntityAvatarTerroriumFloatberrySeed_OnHeatChanged(Entity* entity)
{
    EntityAvatarTerroriumFloatberrySeedState& own = Fields(entity);
    own.timeSinceChange = 0.0f;
    if (own.heat.isHot)
    {
        StartEffectsOnce(entity, kCalloutHot, &own.fireEffects);
        nutty_acres::ShowEffects(Model(entity), kHazeLocator, true);
        if (own.isDoneWhenHot)
        {
            Entity_RunCallouts(entity, kCalloutChanged, nullptr);
            if (own.state != kSeedDone)
            {
                own.state = kSeedDone;
                Entity_SetModelValue(entity, 1, 2, false);
            }
        }
        return;
    }
    Entity_RunCallouts(entity, kCalloutChanged, nullptr);
    nutty_acres::ShowEffects(Model(entity), kHazeLocator, false);
    if (own.endsWhenCold)
    {
        Entity_RunCallouts(entity, kCalloutChanged, nullptr);
        Entity_RemoveWithChildren(entity, 0);
    }
}

// 0x8242D5D8
void EntityAvatarTerroriumFloatberrySeed_SetUpHeatHaze(Entity* entity)
{
    if (!Fields(entity).heat.isHot)
        return;
    const ModelInstanceEffects* const effects = &Model(entity)->effects;
    const uint32_t value = std::bit_cast<uint32_t>(4.0f);
    for (EffectInstance* effect = LocatorList_FindInstanceByName(effects, kHazeLocator); effect;)
    {
        effect->SetParameter(3, value);
        effect->SetParameter(2, value);
        const Effect* const next = LocatorList_FindNextByName(effects, kHazeLocator, effect->ownerEffect);
        effect = next ? next->instance : nullptr;
    }
}
