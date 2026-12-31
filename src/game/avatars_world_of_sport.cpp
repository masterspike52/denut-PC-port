#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "game/actor_mind.h"
#include "game/anim_layers.h"
#include "game/avatar_callouts.h"
#include "game/avatars_banjoland.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_showdown_town.h"
#include "game/avatars_world_of_sport.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/entity_strategy.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/named_assets.h"

using namespace avatars_misc;

namespace
{
constexpr float kTwoPi = 6.2831855f; // flt_8210987C

// The ball cover's params that all of them share.
float s_minWobble = 0.0f;          // 0x82E10068, the wobble's least factor
float s_maxWobble = 0.0f;          // 0x82E1006C, and its most
float s_wobblePeriod = 0.0f;       // 0x82E10070, how long a turn of it takes
float s_wobbleTime = 0.0f;         // 0x82E10074, how long it goes on
float s_upwardSpeedShare = 0.0f;   // 0x82E10078, how much of a body's speed up counts
float s_sidewaysSpeedShare = 0.0f; // 0x82E1007C, and of its speed across
float s_bounceImpulse = 0.0f;      // 0x82E10080, how hard it bounces
int32_t s_scalesByMass = 0; // 0x82E10084, set to scale that by the body's mass
int32_t s_pushesCentre = 0; // 0x82E10088, set to act on the body's centre
const int32_t kHoldsActuator = 0; // 0x82E1008C, set to hold the body's actuator too; nothing does
float s_ignoreTime = 0.0f; // 0x82E10090, how long it leaves a body alone after

constexpr int32_t kDominoStanding = 0;
constexpr int32_t kDominoMoving = 1;
constexpr int32_t kDominoToppled = 2;

constexpr int32_t kHurdleDown = 0;
constexpr int32_t kHurdleUp = 1;
constexpr int32_t kHurdleRising = 2;
constexpr int32_t kHurdleSinking = 3;
constexpr int32_t kSlotSound = 4;

constexpr float kPizzaGrowTime = 2.0f;

EntityAvatarWorldOfSportBallCoverState& BallCover(Entity* entity)
{
    return entity->worldOfSportBallCover;
}

EntityAvatarWorldOfSportHurdleState& Hurdle(Entity* entity)
{
    return entity->worldOfSportHurdle;
}

EntityAvatarWorldOfSportPizzaStallState& PizzaStall(Entity* entity)
{
    return entity->worldOfSportPizzaStall;
}

HavokRigidBody* Body(const Entity* entity)
{
    return static_cast<HavokRigidBody*>(entity->rigidBody);
}

// Gives the body the cover holds back to its own actuator.
void ReleaseBall(const WorldOfSportBallCoverEntry* entry)
{
    if (!entry->holdsActuator)
        return;
    entry->ball->hasNewTarget = 0;
    entry->ball->stopsActuator = 1;
    entry->ball->holdsTarget = 0;
}

// The angle's least turn from start plus half a radian, in 0 up to 2 pi, is under 1.
bool IsUpright(float start, float angle)
{
    constexpr float kInvTwoPi = 0.15915494f;            // flt_82109928
    constexpr double kTwoPiDouble = 6.2831854820251465; // dbl_82109930
    constexpr double kAlmostHalf = 0.49999999;          // dbl_82109918
    const double turns = (start - angle) * kInvTwoPi;
    const float diff = static_cast<float>((turns - std::nearbyint(turns)) * kTwoPiDouble);
    const double moved = (diff + 0.5f) * kInvTwoPi;
    const float wrapped = static_cast<float>((moved - std::nearbyint(moved - kAlmostHalf)) * kTwoPiDouble);
    return wrapped >= 0.0f && wrapped < 1.0f;
}

void MoveHurdleTo(Entity* entity, const Vec4& end, float time)
{
    EntityAvatarWorldOfSportHurdleState& own = Hurdle(entity);
    own.moveTimeLeft = time;
    own.moveDuration = time;
    own.moveTarget = end;
    own.moveStart = entity->position;
}

void StartHurdleDust(Entity* entity)
{
    constexpr int32_t kCalloutDust = 232;
    const InlineArray& dust = Hurdle(entity).dusts;
    auto* const end = InlineArray_End<WorldOfSportHurdleDust>(dust);
    for (auto* entry = InlineArray_Begin<WorldOfSportHurdleDust>(dust); entry < end; ++entry)
    {
        if (entity->world)
            AvatarCallout_RunWithId(entity->callouts, kCalloutDust, AvatarCallout_RunKeepingEffects, nullptr, entity,
                                 &entry->effects);
    }
}

void EndHurdleDust(Entity* entity)
{
    const InlineArray& dust = Hurdle(entity).dusts;
    auto* const end = InlineArray_End<WorldOfSportHurdleDust>(dust);
    for (auto* entry = InlineArray_Begin<WorldOfSportHurdleDust>(dust); entry < end; ++entry)
        CalloutEffects_Stop(entity, &entry->effects);
}

int32_t HasPizzaRoom(const EntityAvatarWorldOfSportPizzaStallState& own)
{
    return own.pizzas.count < own.maxPizzas;
}
} // namespace

// 0x82430AE8
void EntityAvatarWorldOfSportBallCover_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarWorldOfSportBallCoverParams);
}

// 0x82430B00
const ObjectClass* EntityAvatarWorldOfSportBallCover_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarWorldOfSportBallCover_GetSize;
        table.init = EntityAvatarWorldOfSportBallCover_Init;
        table.destroy = EntityAvatarWorldOfSportBallCover_Destroy;
        table.handleMessage = EntityAvatarWorldOfSportBallCover_HandleMessage;
        table.step = EntityAvatarWorldOfSportBallCover_Step;
        table.stepAfterPhysics = EntityAvatarWorldOfSportBallCover_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82430B90
int32_t EntityAvatarWorldOfSportBallCover_Init(Object* object, const ObjCreateParams* createParams)
{
    Entity* const entity = AsEntity(object);
    const auto* const params = static_cast<const EntityAvatarWorldOfSportBallCoverParams*>(createParams);
    EntityAvatarWorldOfSportBallCoverState& own = BallCover(entity);
    own.bounceCue = params->bounceCue;
    own.bounceInterval = params->bounceInterval;
    own.unk0C = params->unk1C8;
    own.wobbleAngle = 0.0f;
    own.ownScale = entity->modelScale;
    own.currentScale = entity->modelScale;
    s_minWobble = params->minWobble;
    s_maxWobble = params->maxWobble;
    s_wobblePeriod = params->wobblePeriod;
    s_wobbleTime = params->wobbleTime;
    s_upwardSpeedShare = params->upwardSpeedShare;
    s_sidewaysSpeedShare = params->sidewaysSpeedShare;
    s_bounceImpulse = params->bounceImpulse;
    s_scalesByMass = params->scalesByMass;
    s_pushesCentre = params->pushesCentre;
    s_ignoreTime = params->ignoreTime;
    InlineArray_Init(&own.bouncedEntities, sizeof(WorldOfSportBallCoverEntry), 16, 0);
    return 1;
}

// 0x82430C68
void EntityAvatarWorldOfSportBallCover_Destroy(Object* object)
{
    InlineArray_Free(&BallCover(AsEntity(object)).bouncedEntities);
}

// 0x82430C70
void EntityAvatarWorldOfSportBallCover_Step(Entity* entity, GameWorld* world)
{
    InlineArray* const entries = &BallCover(entity).bouncedEntities;
    for (auto* entry = InlineArray_Begin<WorldOfSportBallCoverEntry>(*entries);
         entry < InlineArray_End<WorldOfSportBallCoverEntry>(*entries); ++entry)
    {
        if (entry->ignoreTimeLeft == 0.0f)
            continue;
        entry->ignoreTimeLeft = std::fmax(entry->ignoreTimeLeft - entry->ball->frameTime, 0.0f);
        if (entry->ignoreTimeLeft != 0.0f)
            continue;
        ReleaseBall(entry);
        InlineArray_RemoveUnordered(entries, entry);
        --entry;
    }
    EntityAvatarWorldOfSportBallCover_UpdateWobble(entity);
    avatar_Step(entity, world);
}

// 0x82430D38
void EntityAvatarWorldOfSportBallCover_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarWorldOfSportBallCoverState& own = BallCover(entity);
    if (own.bounceDelayLeft != 0.0f)
        own.bounceDelayLeft = std::fmax(own.bounceDelayLeft - entity->frameTime, 0.0f);
    if (own.bounceDelayLeft == 0.0f)
    {
        auto* const end = InlineArray_End<CollisionContact>(entity->collisionInfo.contacts);
        for (auto* contact = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts); contact < end; ++contact)
        {
            EntityAvatarWorldOfSportBallCover_BounceEntity(
                entity, static_cast<Entity*>(contact->otherEntity), &contact->point);
        }
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x82430DC0
void EntityAvatarWorldOfSportBallCover_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsertHavok:
        hkpRigidBody_SetMotionType(Body(entity), 7, 1, 0);
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        InlineArray* const entries = &BallCover(entity).bouncedEntities;
        for (auto* entry = InlineArray_Begin<WorldOfSportBallCoverEntry>(*entries);
             entry < InlineArray_End<WorldOfSportBallCoverEntry>(*entries); ++entry)
        {
            if (removed != entity && removed != entry->ball)
                continue;
            ReleaseBall(entry);
            InlineArray_RemoveUnordered(entries, entry);
            --entry;
        }
        break;
    }
    }
    avatar_HandleMessage(object, message);
}

// 0x82430EE0
void EntityAvatarWorldOfSportBallCover_AddBouncedEntity(Entity* entity, Entity* other)
{
    auto* const entry = static_cast<WorldOfSportBallCoverEntry*>(InlineArray_Push(&BallCover(entity).bouncedEntities));
    entry->ball = other;
    entry->holdsActuator = 0;
    entry->ignoreTimeLeft = s_ignoreTime;
    if (!kHoldsActuator)
        return;
    other->movesToTarget = 0;
    other->hasNewTarget = 1;
    other->targetAngularDamping = 1.0f;
    other->turnsToTarget = 1;
    other->targetTorqueSmoothing = 0.7f;
    other->targetAngularPeriod = 0.0f;
    other->targetRotation = other->rotation;
    entry->holdsActuator = 1;
}

// 0x82430F88
void EntityAvatarWorldOfSportBallCover_UpdateWobble(Entity* entity)
{
    EntityAvatarWorldOfSportBallCoverState& own = BallCover(entity);
    own.wobbleAngle += kTwoPi / s_wobblePeriod * entity->frameTime;
    if (own.wobbleAngle > kTwoPi)
        own.wobbleAngle = 0.0f;
    own.wobbleFactor = Math_Remap(Math_PolynomialSin(own.wobbleAngle), -1.0f, 1.0f, s_minWobble, s_maxWobble);
    if (own.wobbleTimeLeft != 0.0f)
        own.wobbleTimeLeft = std::fmax(own.wobbleTimeLeft - entity->frameTime, 0.0f);
    const float left = Math_Remap(own.wobbleTimeLeft, 0.0f, s_wobbleTime, 0.0f, 1.0f);
    own.currentScale = Math_Remap(left, 0.0f, 1.0f, own.ownScale, own.ownScale * own.wobbleFactor);
    if (entity->modelScale != own.currentScale)
    {
        entity->modelScale = own.currentScale;
        entity->hasTransform = 0;
    }
}

// 0x824310A8
void EntityAvatarWorldOfSportBallCover_BounceEntity(Entity* entity, Entity* other,
                                                                         const Vec4* point)
{
    constexpr int32_t kMotionKeyframed = 6;
    constexpr int32_t kMotionFixed = 7;
    void* const body = other->rigidBody;
    if (!body)
        return;
    const uint8_t motionType = HavokEntity_MotionType(body);
    if (motionType == kMotionFixed || motionType == kMotionKeyframed)
        return;
    EntityAvatarWorldOfSportBallCoverState& own = BallCover(entity);
    for (auto* entry = InlineArray_Begin<WorldOfSportBallCoverEntry>(own.bouncedEntities);
         entry < InlineArray_End<WorldOfSportBallCoverEntry>(own.bouncedEntities); ++entry)
    {
        if (entry->ball == other)
            return;
    }

    const Vec4 velocity = HavokRigidBody_LinearVelocity(body);
    Vec4 across = {velocity.x * s_sidewaysSpeedShare, 0.0f, velocity.z * s_sidewaysSpeedShare, 0.0f};
    const Vec4 whole = {across.x, velocity.y * s_upwardSpeedShare, across.z, 0.0f};
    Vec4 bounce = Vec4_Scaled(Vec3_Normalize(whole), s_bounceImpulse);
    if (s_scalesByMass)
    {
        bounce = Vec4_Scaled(bounce, other->mass);
        across = Vec4_Scaled(across, other->mass);
    }
    if (s_pushesCentre)
    {
        hkpRigidBody_applyLinearImpulse(body, &bounce);
        hkpRigidBody_applyLinearImpulse(body, &across);
    }
    else
    {
        hkpEntity_Activate(body);
        HavokMotion_ApplyPointImpulse(HavokEntity_Motion(body), &bounce, point);
        hkpEntity_Activate(body);
        HavokMotion_ApplyPointImpulse(HavokEntity_Motion(body), &across, point);
    }
    EntityAvatarWorldOfSportBallCover_AddBouncedEntity(entity, other);
    World_PlayCue(entity->world, &own.bounceCue, &entity->position, nullptr, 1.0f);
    own.wobbleAngle = 0.0f;
    own.bounceDelayLeft = own.bounceInterval;
    own.wobbleTimeLeft = s_wobbleTime;
}

// 0x824335A0
void EntityAvatarWorldOfSportDomino_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(AvatarParams);
}

// 0x824335B8
const ObjectClass* EntityAvatarWorldOfSportDomino_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarWorldOfSportDomino_GetSize;
        table.init = EntityAvatarWorldOfSportDomino_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarWorldOfSportDomino_HandleMessage;
        table.stepAfterPhysics = EntityAvatarWorldOfSportDomino_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82433648
int32_t EntityAvatarWorldOfSportDomino_Init(Object* object, const ObjCreateParams*)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarWorldOfSportDominoState& own = entity->worldOfSportDomino;
    own.state = kDominoStanding;
    own.startPosition = entity->position;
    Entity_GetWorldAngles(entity, own.startAngles);
    entity->collisionFlags |= 0x200;
    return 1;
}

// 0x824336A8
void EntityAvatarWorldOfSportDomino_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarWorldOfSportDomino_UpdateState(entity);
    avatar_StepAfterPhysics(entity, world);
}

// 0x824336F0
void EntityAvatarWorldOfSportDomino_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    const int32_t state = entity->worldOfSportDomino.state;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsertHavok:
        if (entity->rigidBody)
            HavokEntity_SetQuality(entity->rigidBody, 3);
        break;
    case kObjMsgObjectGetPenaltyState:
        static_cast<WorldMessagePenaltyState*>(message)->hasNoneYet = state != kDominoToppled;
        return;
    case kObjMsgObjectGetSkittleState:
        static_cast<WorldMessageSkittleState*>(message)->state =
            state == kDominoToppled || state == kDominoMoving ? state : kDominoStanding;
        return;
    }
    avatar_HandleMessage(object, message);
}

// 0x82433768
void EntityAvatarWorldOfSportDomino_UpdateState(Entity* entity)
{
    int32_t& state = entity->worldOfSportDomino.state;
    void* const body = entity->rigidBody;
    const Vec4& velocity = entity->velocity;
    const float speedSquared = velocity.z * velocity.z + velocity.x * velocity.x;
    if (state != kDominoStanding)
    {
        if (state != kDominoMoving)
            return;
        if (body && (!hkpEntity_IsActive(body) || speedSquared <= 1.0f))
            state = kDominoStanding;
    }
    if (EntityAvatarWorldOfSportDomino_IsToppled(entity))
    {
        state = kDominoToppled;
        WorldMessageFallenOver fallen;
        WorldMessage_Init(&fallen, kObjMsgAvatarFallenOver);
        fallen.fallen = entity;
        WorldMessages_Post(entity->world, &fallen);
    }
    else if (!body || (hkpEntity_IsActive(body) && speedSquared > 1.0f))
    {
        state = kDominoMoving;
    }
}

// 0x82433890
bool EntityAvatarWorldOfSportDomino_IsToppled(Entity* entity)
{
    const EntityAvatarWorldOfSportDominoState& own = entity->worldOfSportDomino;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    return !IsUpright(own.startAngles[0], angles[0]) || !IsUpright(own.startAngles[2], angles[2]);
}

// 0x82434CD8
void EntityAvatarWorldOfSportHurdle_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarWorldOfSportHurdleParams);
}

// 0x82434CF0
const ObjectClass* EntityAvatarWorldOfSportHurdle_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarWorldOfSportHurdle_GetSize;
        table.init = EntityAvatarWorldOfSportHurdle_Init;
        table.destroy = EntityAvatarWorldOfSportHurdle_Destroy;
        table.handleMessage = EntityAvatarWorldOfSportHurdle_HandleMessage;
        table.step = EntityAvatarWorldOfSportHurdle_Step;
        table.stepAfterPhysics = EntityAvatarWorldOfSportHurdle_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82434D80
int32_t EntityAvatarWorldOfSportHurdle_Init(Object* object, const ObjCreateParams* createParams)
{
    EntityAvatarWorldOfSportHurdleState& own = Hurdle(AsEntity(object));
    const auto* const params = static_cast<const EntityAvatarWorldOfSportHurdleParams*>(createParams);
    own.riseTime = params->riseTime;
    own.sinkTime = params->sinkTime;
    own.riseHeight = params->riseHeight;
    own.state = kHurdleDown;
    own.wantsChange = 0;
    InlineArray_Init(&own.dusts, sizeof(WorldOfSportHurdleDust), 8, 0);
    return 1;
}

// 0x82434DE0
void EntityAvatarWorldOfSportHurdle_Destroy(Object* object)
{
    InlineArray_Free(&Hurdle(AsEntity(object)).dusts);
}

// 0x82434DE8
void EntityAvatarWorldOfSportHurdle_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarWorldOfSportHurdleState& own = Hurdle(entity);
    own.stateTime += entity->frameTime;
    own.moveTimeLeft = std::fmax(own.moveTimeLeft - entity->frameTime, 0.0f);
    auto* const end = InlineArray_End<WorldOfSportHurdleDust>(own.dusts);
    for (auto* entry = InlineArray_Begin<WorldOfSportHurdleDust>(own.dusts); entry < end; ++entry)
    {
        if (CalloutEffects_HasRunning(entity, &entry->effects))
            CalloutEffects_PlaceAlong(entity, &entry->effects, &entry->position, &entry->direction);
    }
    avatar_Step(entity, world);
}

// 0x82434E98
void EntityAvatarWorldOfSportHurdle_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarWorldOfSportHurdleState& own = Hurdle(entity);
    if (own.wantsChange)
    {
        if (own.state == kHurdleUp)
            EntityAvatarWorldOfSportHurdle_SetState(entity, kHurdleSinking);
        else if (own.state == kHurdleDown)
            EntityAvatarWorldOfSportHurdle_SetState(entity, kHurdleRising);
    }
    if (own.state == kHurdleRising)
    {
        if (entity->position.y >= own.upPosition.y - 0.1f && entity->velocity.y <= 0.1f && own.stateTime > own.riseTime)
            EntityAvatarWorldOfSportHurdle_SetState(entity, kHurdleUp);
    }
    else if (own.state == kHurdleSinking)
    {
        if (entity->position.y <= own.downPosition.y + 0.1f && own.stateTime > own.sinkTime)
            EntityAvatarWorldOfSportHurdle_SetState(entity, kHurdleDown);
    }

    const float t = own.moveDuration > 0.0f ? (own.moveDuration - own.moveTimeLeft) / own.moveDuration : 0.0f;
    const float eased = -(Math_PolynomialCos(t * std::numbers::pi_v<float>) * 0.5f - 0.5f);
    const Vec4 position = Vec4_AddScaled(own.moveStart, Vec4_Sub(own.moveTarget, own.moveStart), eased);
    hkpKeyFrameUtility_applyHardKeyFrame(&position, &own.startRotation, 1.0f / entity->frameTime, entity->rigidBody);
    avatar_StepAfterPhysics(entity, world);
}

// 0x82435078
void EntityAvatarWorldOfSportHurdle_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarWorldOfSportHurdleState& own = Hurdle(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsertHavok:
        hkpRigidBody_SetMotionType(Body(entity), 6, 1, 0);
        break;
    case kObjMsgSceneAvatarInserted:
        avatar_HandleMessage(object, message);
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == entity)
            EntityAvatarWorldOfSportHurdle_CollectDustLocators(entity);
        return;
    case kObjMsgSceneBegin:
        own.upPosition = entity->position;
        own.upPosition.y += own.riseHeight;
        own.downPosition = entity->position;
        own.startRotation = entity->rotation;
        own.moveTarget = entity->position;
        own.moveStart = entity->position;
        break;
    case kMsgBanjoChallengeStart:
        if (InChallenge(entity))
            EntityAvatarWorldOfSportHurdle_SetState(entity, kHurdleRising);
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82435188
int32_t EntityAvatarWorldOfSportHurdle_SetState(Entity* entity, int32_t state)
{
    constexpr int32_t kCalloutSinking = 187;
    constexpr int32_t kCalloutStop = 188;
    constexpr int32_t kCalloutRising = 238;
    EntityAvatarWorldOfSportHurdleState& own = Hurdle(entity);
    own.wantsChange = 0;
    switch (state)
    {
    case kHurdleDown:
        Entity_RunCallouts(entity, kCalloutStop, nullptr);
        EndHurdleDust(entity);
        break;
    case kHurdleUp:
        if (own.state == kHurdleDown)
            MoveHurdleTo(entity, own.upPosition, entity->frameTime);
        Entity_RunCallouts(entity, kCalloutStop, nullptr);
        EndHurdleDust(entity);
        break;
    case kHurdleRising:
        if (own.state != kHurdleDown)
            return 0;
        MoveHurdleTo(entity, own.upPosition, own.riseTime);
        Entity_RunCallouts(entity, kCalloutRising, nullptr);
        StartHurdleDust(entity);
        break;
    case kHurdleSinking:
        if (own.state != kHurdleUp)
            return 0;
        MoveHurdleTo(entity, own.downPosition, own.sinkTime);
        Entity_RunCallouts(entity, kCalloutSinking, nullptr);
        StartHurdleDust(entity);
        break;
    }
    if (state != kHurdleRising && state != kHurdleSinking)
        StopSound(entity, kSlotSound);
    own.state = state;
    own.stateTime = 0.0f;
    return 1;
}

// 0x824353F8
void EntityAvatarWorldOfSportHurdle_CollectDustLocators(Entity* entity)
{
    constexpr const char* kLocatorName = "fixedDustLocator";
    const ModelInstanceEffects* const locators = &Model(entity)->effects;
    const Vec4 origin = entity->position;
    const float scale = entity->modelScale;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    for (Effect* locator = LocatorList_FindByName(locators, kLocatorName); locator;
         locator = LocatorList_FindNextByName(locators, kLocatorName, locator))
    {
        auto* const entry = static_cast<WorldOfSportHurdleDust*>(InlineArray_Push(&Hurdle(entity).dusts));
        std::memset(entry, 0, sizeof(*entry));
        entry->locator = locator;
        locator->position = Vec4_Scaled(locator->position, scale);
        locator->placedPosition = locator->position;
        entry->position = Vec4_Add(Vector3_RotateByEuler(angles, locator->position), origin);
        entry->direction = Vector3_RotateByEuler(angles, locator->placedAxis);
    }
}

// 0x82435510
void EntityAvatarWorldOfSportPizzaStall_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarWorldOfSportPizzaStallParams);
}

// 0x82435528
const ObjectClass* EntityAvatarWorldOfSportPizzaStall_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarWorldOfSportPizzaStall_GetSize;
        table.init = EntityAvatarWorldOfSportPizzaStall_Init;
        table.destroy = EntityAvatarWorldOfSportPizzaStall_Destroy;
        table.handleMessage = EntityAvatarWorldOfSportPizzaStall_HandleMessage;
        table.step = EntityAvatarWorldOfSportPizzaStall_Step;
        table.stepAfterPhysics = EntityAvatarWorldOfSportPizzaStall_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x824355B8
int32_t EntityAvatarWorldOfSportPizzaStall_Init(Object* object, const ObjCreateParams* createParams)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarWorldOfSportPizzaStallState& own = PizzaStall(entity);
    const auto* const params = static_cast<const EntityAvatarWorldOfSportPizzaStallParams*>(createParams);
    own.pizzaSpeed = params->pizzaSpeed;
    own.maxPizzas = params->maxPizzas;
    own.timeSincePizza = 0.0f;
    own.pizzaAsset = params->pizzaAsset;
    own.startPosition = entity->position;
    Entity_GetWorldAngles(entity, own.startAngles);
    own.unk40 = 0;
    Entity_GetOrCreateAnimSlots(entity, 1);
    InlineArray_Init(&own.pizzas, sizeof(WorldOfSportPizzaStallEntry), 0, 0);
    return 1;
}

// 0x82435648
void EntityAvatarWorldOfSportPizzaStall_Destroy(Object* object)
{
    InlineArray_Free(&PizzaStall(AsEntity(object)).pizzas);
}

// 0x82435650
void EntityAvatarWorldOfSportPizzaStall_Step(Entity* entity, GameWorld* world)
{
    avatar_Step(entity, world);
    EntityAvatarWorldOfSportPizzaStallState& own = PizzaStall(entity);
    const float step = entity->frameTime;
    for (auto* entry = InlineArray_Begin<WorldOfSportPizzaStallEntry>(own.pizzas);
         entry < InlineArray_End<WorldOfSportPizzaStallEntry>(own.pizzas); ++entry)
    {
        entry->age += step;
        float scale;
        if (entry->age >= kPizzaGrowTime)
        {
            if (entry->isFullSize)
            {
                WorldMessageInteractState state;
                WorldMessage_Init(&state, kObjMsgObjectGetInteractState);
                SendTo(entry->pizza, &state);
                if (state.state)
                {
                    InlineArray_Remove(&own.pizzas, entry);
                    --entry;
                }
                continue;
            }
            scale = 1.0f;
            entry->isFullSize = 1;
        }
        else
        {
            scale = std::fmax(entry->age * 0.5f, 0.001f);
        }
        Entity_SetScale(entry->pizza, scale, 1);
    }

    const int32_t room = HasPizzaRoom(own);
    if (own.wasBoltHeadTurnable != room)
    {
        Entity_SetBoltHeadActive(entity, room);
        own.wasBoltHeadTurnable = room;
    }
    own.timeSincePizza += entity->frameTime;
}

// 0x82435790
void EntityAvatarWorldOfSportPizzaStall_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    const InlineArray& pizzas = PizzaStall(entity).pizzas;
    auto* const end = InlineArray_End<WorldOfSportPizzaStallEntry>(pizzas);
    for (auto* entry = InlineArray_Begin<WorldOfSportPizzaStallEntry>(pizzas); entry < end; ++entry)
    {
        const Entity* const pizza = entry->pizza;
        if (entry->wasActivated || !pizza || !pizza->world || !pizza->rigidBody)
            continue;
        hkpEntity_Activate(pizza->rigidBody);
        entry->wasActivated = 1;
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x82435810
void EntityAvatarWorldOfSportPizzaStall_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kCalloutMade = 9;
    Entity* const entity = AsEntity(object);
    EntityAvatarWorldOfSportPizzaStallState& own = PizzaStall(entity);
    auto* const begin = InlineArray_Begin<WorldOfSportPizzaStallEntry>(own.pizzas);
    auto* const end = InlineArray_End<WorldOfSportPizzaStallEntry>(own.pizzas);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarInserted:
        for (auto* entry = begin; entry < end; ++entry)
        {
            if (static_cast<const WorldMessageAvatarInserted*>(message)->object != entry->pizza)
                continue;
            Entity_RunCallouts(entry->pizza, kCalloutMade, nullptr);
            Entity_SetScale(entry->pizza, 0.01f, 0);
        }
        break;
    case kObjMsgSceneAvatarRemoved:
        for (auto* entry = begin; entry < end; ++entry)
        {
            if (static_cast<const WorldMessageAvatarInserted*>(message)->object == entry->pizza)
            {
                InlineArray_RemoveUnordered(&own.pizzas, entry);
                break;
            }
        }
        break;
    case kObjMsgSceneBegin:
        own.wasBoltHeadTurnable = HasPizzaRoom(own);
        Entity_RegisterBoltHead(entity, own.wasBoltHeadTurnable, 0, 0, 0.0f, 0.0f, 0);
        if (!own.spawnLocator)
            own.spawnLocator = LocatorList_FindByName(&Model(entity)->effects, "pizzaSpawnLocator");
        break;
    case kObjMsgBanjoBoltHeadActivated:
        EntityAvatarWorldOfSportPizzaStall_SpawnPizzaAtLocator(entity);
        static_cast<WorldMessageBoltHeadActivated*>(message)->canTurnAgain = HasPizzaRoom(own);
        break;
    case kObjMsgBanjoBoltHeadLockOn:
        static_cast<WorldMessageBoltHeadLockOn*>(message)->canBeTurned = 1;
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82435988
void EntityAvatarWorldOfSportPizzaStall_SpawnPizzaAtLocator(Entity* entity)
{
    constexpr float kThreeQuarterTurn = 4.712389f;
    EntityAvatarWorldOfSportPizzaStallState& own = PizzaStall(entity);
    Vec4 position{};
    Vec4 direction{};
    float angles[3]{};
    EntityAvatarWorldOfSportPizzaStall_GetSpawnLocatorTransform(entity, &position, angles, &direction);
    angles[0] += kThreeQuarterTurn;
    Entity* const pizza = AsEntity(
        World_CreateObjectAt(entity->world, &own.pizzaAsset, &position, angles, 1.0f, entity->gameRef, 0, 0));
    if (!pizza)
        return;
    pizza->velocity = Vec4_Scaled(Vec3_Normalize(direction), own.pizzaSpeed);
    auto* const entry = static_cast<WorldOfSportPizzaStallEntry*>(InlineArray_Push(&own.pizzas));
    entry->pizza = pizza;
    entry->isFullSize = 0;
    entry->unk08 = 1;
    entry->age = 0.0f;
    entry->wasActivated = 0;
    own.timeSincePizza = 0.0f;
}

// 0x82435A90
int32_t EntityAvatarWorldOfSportPizzaStall_GetSpawnLocatorTransform(Entity* entity, Vec4* position, float* angles,
                                                                    Vec4* direction)
{
    EntityAvatarWorldOfSportPizzaStallState& own = PizzaStall(entity);
    if (!own.spawnLocator)
        own.spawnLocator = LocatorList_FindByName(&Model(entity)->effects, "pizzaSpawnLocator");
    if (!own.spawnLocator)
        return 0;
    if (position)
        *position = own.spawnLocator->placedPosition;
    if (direction)
        *direction = own.spawnLocator->placedAxis;
    if (angles)
    {
        Vector3_ToPitchYaw(&angles[0], &angles[1], own.spawnLocator->placedAxis);
        angles[2] = 0.0f;
    }
    return 1;
}

// 0x82436B58
void EntityAvatarWorldOfSportSumoBlock_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarWorldOfSportSumoBlockParams);
}

// 0x82436B70
const ObjectClass* EntityAvatarWorldOfSportSumoBlock_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarWorldOfSportSumoBlock_GetSize;
        table.init = EntityAvatarWorldOfSportSumoBlock_Init;
        table.destroy = ObjectClass_DoNothing;
        table.step = EntityAvatarWorldOfSportSumoBlock_Step;
        return table;
    }();
    return &objectClass;
}

// 0x82436C00
int32_t EntityAvatarWorldOfSportSumoBlock_Init(Object* object, const ObjCreateParams* createParams)
{
    EntityAvatarWorldOfSportSumoBlockState& own = AsEntity(object)->worldOfSportSumoBlock;
    const auto* const params = static_cast<const EntityAvatarWorldOfSportSumoBlockParams*>(createParams);
    own.impactCue = params->impactCue;
    own.impactInterval = params->impactInterval;
    own.minImpulse = params->minImpulse;
    return 1;
}

// 0x82436C28
void EntityAvatarWorldOfSportSumoBlock_Step(Entity* entity, GameWorld* world)
{
    constexpr uint32_t kContactUnmovable = 0x1;
    constexpr uint32_t kFlagIgnored = 0x4;
    constexpr uint32_t kRecordFromPhysics = 0x800000;
    EntityAvatarWorldOfSportSumoBlockState& own = entity->worldOfSportSumoBlock;
    if (own.impactDelayLeft != 0.0f)
        own.impactDelayLeft = std::fmax(own.impactDelayLeft - entity->frameTime, 0.0f);
    if (own.impactDelayLeft == 0.0f)
    {
        const auto* contact = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts);
        const auto* const end = InlineArray_End<CollisionContactRecord>(entity->collisionInfo.records);
        for (const auto* record = InlineArray_Begin<CollisionContactRecord>(entity->collisionInfo.records); record < end;
             ++record, ++contact)
        {
            if ((record->flags & kFlagIgnored) || !(record->flags & kRecordFromPhysics) || !(record->flags & kContactUnmovable) ||
                !(contact->impulse > own.minImpulse))
                continue;
            if (own.impactCue)
                World_PlayCue(world, &own.impactCue, &entity->position, nullptr, 1.0f);
            own.impactDelayLeft = own.impactInterval;
            break;
        }
    }
    avatar_Step(entity, world);
}

// 0x82443B38
const ObjectClass* EntityPropsTestTrackHurdle_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = avatarSubclass_GetSize;
        table.init = EntityPropsTestTrackHurdle_Init;
        table.destroy = EntityPropsTestTrackHurdle_Destroy;
        table.handleMessage = EntityPropsTestTrackHurdle_HandleMessage;
        table.step = EntityPropsTestTrackHurdle_Step;
        return table;
    }();
    return &objectClass;
}

// 0x82443BC8. The Xbox also makes an empty vector at 0xAC4, which nothing ever fills or reads.
int32_t EntityPropsTestTrackHurdle_Init(Object* object, const ObjCreateParams*)
{
    AsEntity(object)->testTrackHurdle.isBroken = 0;
    return 1;
}

// 0x82443C28. On the Xbox it frees that vector.
void EntityPropsTestTrackHurdle_Destroy(Object*)
{
}

// 0x82443C80
void EntityPropsTestTrackHurdle_Step(Entity* entity, GameWorld* world)
{
    for (const MovingPart* part = entity->movingParts; part < entity->movingPartsEnd; ++part)
    {
        if (part->worldState == 1)
            entity->testTrackHurdle.isBroken = 1;
    }
    avatar_Step(entity, world);
}

// 0x82443CC8
void EntityPropsTestTrackHurdle_HandleMessage(Object* object, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type != kObjMsgObjectGetPenaltyState)
    {
        avatar_HandleMessage(object, message);
        return;
    }
    const Entity* const entity = AsEntity(object);
    auto* const state = static_cast<WorldMessagePenaltyState*>(message);
    state->hasNoneYet = entity->testTrackHurdle.isBroken == 0;
    const AssetId* const level = &entity->world->level->gameId;
    const AssetId other = AssetId_FromName("aid_challenge_banjoxdlc_carpark_act1_game5part2", '\0');
    if (Movie_SameAsset(&g_benHurdleChallengeId, level) || Movie_SameAsset(&other, level))
        state->pointsEach = 1.0f;
}
