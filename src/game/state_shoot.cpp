#include "game/state_shoot.h"

#include <algorithm>
#include <cmath>

#include "game/actor_drone.h"
#include "game/actor_mind.h"
#include "game/actuator.h"
#include "game/animation.h"
#include "game/avatar_callouts.h"
#include "game/avatar_projectile.h"
#include "game/avatar_projectiles.h"
#include "game/avatars_nutty_acres.h"
#include "game/entity_math.h"
#include "game/entity_strategy.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/object_grid.h"
#include "game/script_conditions.h"
#include "game/state_attack.h"
#include "game/state_common.h"
#include "game/state_util.h"
#include "game/vehicle_messages.h"
#include "game/world_effects.h"
#include "game/worlds.h"

using namespace actor_state;

namespace
{
const TargetBox* TargetOf(const Entity* entity)
{
    return entity->mind ? entity->mind->target : nullptr;
}

// The middle of the target, taken on along its velocity.
Vec4 MiddleOf(const TargetBox* target, float lead)
{
    Vec4 point = target->shape.base;
    point.y += target->shape.axis.y * 0.5f;
    return lead != 0.0f ? Add(point, Times(target->velocity, lead)) : point;
}

// Has what moves its body turn it to face along the vector.
void TurnAlong(ActorBody* body, const Vec4& along)
{
    float yaw;
    float sine;
    float cosine;
    Vector3_ToYaw(&yaw, along);
    Math_SinCos(yaw * 0.5f, &sine, &cosine);
    body->mover->goalRotation = Vec4{0.0f, sine, 0.0f, cosine};
    body->mover->hasGoalRotation = 1;
}

constexpr uint32_t kShootAims = 0;
constexpr uint32_t kShootWaits = 1;
constexpr uint32_t kShootFires = 2;
constexpr uint32_t kShootEnds = 3;

struct EntityStateShoot : ActorState
{
    uint32_t phase;      // 0x60, the phase
    float firstAimTime;  // 0x64, how long it aims before the first shot
    float aimTimeLeft;   // 0x68, what's left of it
    float firstWaitTime; // 0x6C, how long it waits before the first shot, aim kept
    float waitTimeLeft;  // 0x70, what's left of it
    uint8_t unk74[8];
    float nextAimTime;        // 0x7C, firstAimTime for the shots after
    float nextWaitTime;       // 0x80, and firstWaitTime
    float fullLeadDistanceSq; // 0x84, the square of the distance it aims the furthest ahead at
    int32_t shotsFired;       // 0x88, the shots fired
    int32_t shotCount;        // 0x8C, how many it has
    int32_t isFiring;         // 0x90, set while its firing animation runs
    float leadTime;           // 0x94, how far ahead of the target it aims, in seconds
    AssetId projectile;       // 0x98, what it fires
    InlineArray projectiles;  // 0x9C, those left, AvatarProjectile pointers
};
struct EntityStateShootParams : ActorStateParams
{
    struct Kind
    {
        float firstAimTime;     // 0x00
        float firstWaitTime;    // 0x04
        float fullLeadDistance; // 0x08
        float nextAimTime;      // 0x0C
        float nextWaitTime;     // 0x10
        int32_t shotCount;      // 0x14
        uint32_t unk18;
        AssetId projectile; // 0x1C
    };
    Kind kinds[5]; // 0xA8, per kind of body
};
static_assert(sizeof(EntityStateShootParams) == 0x148);
} // namespace

// 0x8246E358. The Xbox gives its own 176 bytes.
void entityStateShoot_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateShoot);
    sizes->paramsSize = sizeof(EntityStateShootParams);
}

// 0x8246E9A8. Fires the projectile forward from in front of it.
void entityStateShoot_FireProjectile(EntityStateShoot* self, AvatarProjectile* projectile)
{
    constexpr float kAhead = 1.5f;
    Entity* const entity = self->body->entity;
    const float scale = 1.0f / (entity->modelScale * entity->scaleZ);
    const Vec4 direction = Times(entity->transform.r[2], scale);
    const Vec4 position = Add(entity->position, Times(direction, kAhead));
    const Vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f};
    const Vec4 velocity{};
    TargetBox* const target = entity->mind ? entity->mind->target : nullptr;
    entityAvatarProjectile_Launch(projectile, &position, &rotation, &direction, &velocity, 0, 0, entity, target, false);
    ++self->shotsFired;
}

// 0x8246E868. Firing goes straight on to aiming the next, or to the end once there are none left.
void entityStateShoot_SetPhase(EntityStateShoot* self, uint32_t phase)
{
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    while (true)
    {
        if (!self->isFiring)
        {
            Avatar_SetAnimLayerTime(entity, 0, 0.0f);
            Avatar_HoldAnimLayer(entity, 0);
        }
        self->phase = phase;
        if (phase != kShootFires)
            break;

        Avatar_ReleaseAnimLayer(entity, 0);
        self->isFiring = 1;
        AvatarProjectile* ready = nullptr;
        for (auto** it = InlineArray_Begin<AvatarProjectile*>(self->projectiles);
             it < InlineArray_End<AvatarProjectile*>(self->projectiles); ++it)
        {
            if ((*it)->state != kProjectileStateIdle)
                continue;
            ready = *it;
            InlineArray_RemoveUnordered(&self->projectiles, it);
            break;
        }
        if (ready)
            entityStateShoot_FireProjectile(self, ready);
        phase = ready ? kShootAims : kShootEnds;
    }
    if (phase == kShootAims)
        self->aimTimeLeft = self->shotsFired ? self->nextAimTime : self->firstAimTime;
    else if (phase == kShootWaits)
        self->waitTimeLeft = self->shotsFired ? self->nextWaitTime : self->firstWaitTime;
    else if (phase == kShootEnds)
        self->nextState = actorState_GetStandState(body);
}

// 0x8246E3E0
int32_t entityStateShoot_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateShoot*>(object);
    const auto* const own = static_cast<const EntityStateShootParams*>(params);
    constexpr float kLead = 0.5f;
    ActorBody* const body = self->body;
    const EntityStateShootParams::Kind& kind = own->kinds[actorBody_GetSizeIndex(body)];
    if (body->physicsKind != 1)
        return 0;
    self->firstAimTime = kind.firstAimTime;
    self->firstWaitTime = kind.firstWaitTime;
    self->nextAimTime = kind.nextAimTime;
    self->nextWaitTime = kind.nextWaitTime;
    self->shotsFired = 0;
    self->waitTimeLeft = 0.0f;
    self->fullLeadDistanceSq = kind.fullLeadDistance * kind.fullLeadDistance;
    self->shotCount = kind.shotCount;
    self->leadTime = kLead;
    self->projectile = kind.projectile;

    Entity* const entity = body->entity;
    GameWorld* const world = entity->world;
    InlineArray_Init(&self->projectiles, sizeof(AvatarProjectile*), self->shotCount, 0);
    auto* const shot = static_cast<AvatarProjectileParams*>(Asset_AllocCopy(&self->projectile));
    shot->worldAddress = Caff_Address(world);
    shot->firedFrom = Caff_Address(entity);
    for (int32_t i = 0; i < self->shotCount; ++i)
    {
        Object* const projectile =
            Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(shot)), shot, nullptr);
        *static_cast<AvatarProjectile**>(InlineArray_Push(&self->projectiles)) =
            static_cast<AvatarProjectile*>(reinterpret_cast<Entity*>(projectile));
    }
    Mem_Free(shot);
    entityStateShoot_SetPhase(self, kShootAims);
    return 1;
}

// 0x8246E510
void entityStateShoot_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateShoot*>(object);
    ActorBody* const body = self->body;
    if (body->physicsKind == 1 && body->mover)
        body->mover->hasGoalRotation = 0;
    while (InlineArray_Begin<AvatarProjectile*>(self->projectiles) != InlineArray_End<AvatarProjectile*>(self->projectiles))
    {
        auto** const first = InlineArray_Begin<AvatarProjectile*>(self->projectiles);
        entityAvatarProjectile_Orphan(*first);
        InlineArray_RemoveUnordered(&self->projectiles, first);
    }
    InlineArray_Free(&self->projectiles);
    Avatar_ReleaseAnimLayer(body->entity, 0);
}

// 0x8246E598
void entityStateShoot_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateShoot*>(object);
    if (self->phase != kShootAims && self->phase != kShootWaits)
        return;
    if (self->isFiring && AnimationDone(entity))
    {
        Avatar_SetAnimLayerTime(entity, 0, 0.0f);
        Avatar_HoldAnimLayer(entity, 0);
        self->isFiring = 0;
    }
    if (self->phase == kShootWaits)
    {
        if (self->waitTimeLeft != 0.0f)
            self->waitTimeLeft = CountDown(self->waitTimeLeft, entity->frameTime);
        if (self->waitTimeLeft <= 0.0f)
            entityStateShoot_SetPhase(self, kShootFires);
        return;
    }
    if (self->aimTimeLeft != 0.0f)
        self->aimTimeLeft = CountDown(self->aimTimeLeft, entity->frameTime);
    if (self->aimTimeLeft <= 0.0f)
    {
        entityStateShoot_SetPhase(self, kShootWaits);
        return;
    }
    const TargetBox* const target = TargetOf(entity);
    if (!target)
        return;
    Vec4 aim = MiddleOf(target, 0.0f);
    if (self->leadTime != 0.0f)
    {
        const Vec4 way = Minus(entity->position, aim);
        const float lead = Math_Remap(Dot(way, way), 0.0f, self->fullLeadDistanceSq, self->leadTime * 0.5f, self->leadTime);
        aim = Add(aim, Times(target->velocity, lead));
    }
    TurnAlong(body, Minus(aim, entity->position));
}

// 0x8246E370
const ObjectClass* EntityStateShoot_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateShoot_GetSize, entityStateShoot_Init,
                                                entityStateShoot_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateShoot_Step,
                                               ObjectClass_DoNothing};
    return &objectClass;
}

namespace
{
constexpr int32_t kSuckRuns = 0;
constexpr int32_t kSuckEnds = 1;

struct EntityStateSuckOrBlow : ActorState
{
    LevelPusher* pusher; // 0x60, what pushes in front of it
    float startRadius;  // 0x64, its radius at the start
    float endRadius;    // 0x68, and at the end
    float length;       // 0x6C, its length
    float freeLength;   // 0x70, how much of that is free
    float freeFraction; // 0x74, and over it
    float strength;     // 0x78, its strength, below 0 to suck
    float duration;     // 0x7C, how long it lasts
    float timeLeft;     // 0x80, what's left of that
    int32_t sucks;      // 0x84, set when it sucks
    AssetId loopCue;    // 0x88, the cue while it runs
    AssetId endCue;     // 0x8C, and at the end
    AudioEmitterHandle loopEmitter; // 0x90, loopCue playing
    int32_t spreadsPushed;          // 0x9C, pusher's nextSpreads
    int32_t phase;                  // 0xA0, the phase
    float leadTime;                 // 0xA4, how far ahead of the target it turns, in seconds
    uint8_t unkA8[4];
    WindFunnelEffect* funnels; // 0xAC, its funnels
};
struct EntityStateSuckOrBlowParams : ActorStateParams
{
    struct Kind
    {
        float startRadius; // 0x00
        float endRadius;   // 0x04
        float length;      // 0x08
        float strength;    // 0x0C
        float duration;    // 0x10
    };
    Kind kinds[5];         // 0xA8, per kind of body
    AssetId loopCue;       // 0x10C
    AssetId endCue;        // 0x110
    int32_t spreadsPushed; // 0x114
};
static_assert(sizeof(EntityStateSuckOrBlowParams) == 0x118);
} // namespace

// 0x82472000. The Xbox gives its own 176 bytes.
void entityStateSuckOrBlow_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateSuckOrBlow);
    sizes->paramsSize = sizeof(EntityStateSuckOrBlowParams);
}

// 0x82472D80
void entityStateSuckOrBlow_CreateFunnels(EntityStateSuckOrBlow* self)
{
    Entity* const entity = self->body->entity;
    const Vec4 position = entity->body->entity->position;
    const Vec4 direction = Vector3_MoveAlongYaw(Vec4{}, Facing(entity), 1.0f);
    self->funnels = new WindFunnelEffect(entity->world, &position, &direction, self->length, self->startRadius, self->endRadius);
    if (self->strength > 0.0f)
        self->funnels->blowsOut = 1;
}

// 0x82472CB0
void entityStateSuckOrBlow_SetPhase(EntityStateSuckOrBlow* self, int32_t phase)
{
    ActorBody* const body = self->body->entity->body;
    Entity* const entity = body->entity;
    self->phase = phase;
    if (phase == kSuckRuns)
    {
        self->timeLeft = self->duration;
        if (self->loopCue)
        {
            self->loopEmitter = AudioEmitterHandle{nullptr, 0xFFFFFFFFu, -1};
            AudioEmitter_PlayCue(&entity->world->audioWorkspace, &self->loopEmitter, &self->loopCue, entity, 4, &entity->position,
                                 nullptr, 1.0f);
        }
        entityStateSuckOrBlow_CreateFunnels(self);
    }
    else if (phase == kSuckEnds)
    {
        self->nextState = actorState_GetStandState(body);
    }
}

// 0x82472088
int32_t entityStateSuckOrBlow_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateSuckOrBlow*>(object);
    const auto* const own = static_cast<const EntityStateSuckOrBlowParams*>(params);
    constexpr float kLead = 0.25f;
    ActorBody* const body = self->body;
    const EntityStateSuckOrBlowParams::Kind& kind = own->kinds[actorBody_GetSizeIndex(body)];
    self->startRadius = kind.startRadius;
    self->endRadius = kind.endRadius;
    self->length = kind.length;
    self->freeLength = kind.length;
    self->strength = kind.strength;
    self->duration = kind.duration;
    self->leadTime = kLead;
    self->spreadsPushed = own->spreadsPushed;
    self->loopCue = own->loopCue;
    self->endCue = own->endCue;
    if (self->strength < 0.0f)
        self->sucks = 1;

    float angles[3] = {0.0f, Facing(body->entity), 0.0f};
    ActorRigidMover* const mover = body->mover;
    mover->goalRotation = Quat_Normalize(Quat_FromEuler(angles));
    mover->hasGoalRotation = 1;
    mover->goalPosition = body->entity->position;
    mover->hasGoalPosition = 1;
    entityStateSuckOrBlow_SetPhase(self, kSuckRuns);
    return 1;
}

// 0x82472608
void entityStateSuckOrBlow_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateSuckOrBlow*>(object);
    Entity* const entity = self->body->entity;
    LetGo(entity->body);
    if (self->pusher)
    {
        self->pusher->isReleased = 1;
        self->pusher = nullptr;
    }
    if (AudioEmitter_IsPlaying(&self->loopEmitter))
        AudioEmitter_Release(&self->loopEmitter, true, 0);
    if (self->endCue)
        World_PlayCue(entity->world, &self->endCue, &entity->position, nullptr, 1.0f);
    if (self->funnels)
    {
        self->funnels->stopMode = 1;
        self->funnels = nullptr;
    }
}

// 0x82472B98
void entityStateSuckOrBlow_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntityStateSuckOrBlow*>(object);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kMsgActorFindAttackReaction)
    {
        auto* const ask = static_cast<AttackReactionMessage*>(message);
        const TargetBox* const target = TargetOf(self->body->entity);
        const Entity* const wanted = target ? target->entity : nullptr;
        if (wanted && ask->source->hitter == wanted && !target->kind && wanted->body->attackingCount)
        {
            ask->reaction = 1;
            ask->isAnswered = 1;
        }
        else if (self->sucks && !ask->source->isThrowContact)
        {
            ask->reaction = 0;
            ask->isAnswered = 1;
        }
    }
    else if (type == kObjMsgSceneRigidBodyRemoved)
    {
        void* const removed = static_cast<const WorldMessageRigidBody*>(message)->body;
        if (self->pusher && self->pusher->phantom && removed)
            LevelPusherPhantom_RemoveEntity(self->pusher->phantom, removed);
    }
    actorState_HandleMessage(object, message);
}

// 0x82472E50. Has it suck harder the further the target is, and blow it off again up close as it runs from it.
void entityStateSuckOrBlow_UpdatePusherStrength(EntityStateSuckOrBlow* self, Entity* entity)
{
    constexpr float kNearest = 0.12f;
    constexpr float kFar = 0.25f;
    constexpr float kBlow = -0.12f;
    constexpr float kFurthest = 1.2f;
    float strength = self->strength;
    if (const TargetBox* const target = TargetOf(entity))
    {
        const Entity* const other = target->entity;
        const Vec4 way = Minus(target->shape.base, entity->position);
        const float nearest = self->freeLength * kNearest * (self->freeLength * kNearest);
        const float furthest = self->freeLength * kFar * (self->freeLength * kFar);
        const float gap = Dot(way, way) - entity->modelScale * entity->capsuleRadius * entity->scaleZ -
                          other->modelScale * other->capsuleRadius * other->scaleZ;
        const float along = Dot(Vec3_Normalize(target->velocity), Vec3_Normalize(way));
        if (along < 0.0f)
        {
            if (gap < furthest)
                strength = Math_Remap(gap, nearest, furthest, strength * kBlow, 0.0f);
        }
        else if (gap < nearest)
        {
            strength = 0.0f;
        }
        else if (gap < furthest)
        {
            strength = Math_Remap(gap, nearest, furthest, 0.0f, strength);
        }
        else
        {
            strength = Math_Remap(gap, furthest, self->freeLength, self->strength, self->strength * kFurthest);
        }
        strength += std::fabs(along) * 0.5f * strength;
    }
    self->pusher->nextStrength = strength;
}

// 0x824726E0
void entityStateSuckOrBlow_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateSuckOrBlow*>(object);
    constexpr float kRaised = 0.25f;
    constexpr float kLeastChange = 0.05f;
    constexpr float kRate = 0.8f;
    constexpr float kFunnelLength = 1.1f;
    const TargetBox* const target = TargetOf(entity);
    if (self->phase)
        return;
    if (self->timeLeft != 0.0f)
        self->timeLeft = CountDown(self->timeLeft, entity->frameTime);
    if (!target || self->timeLeft <= 0.0f)
    {
        entityStateSuckOrBlow_SetPhase(self, kSuckEnds);
        return;
    }
    const Vec4 aim = MiddleOf(target, self->leadTime);
    if (Entity* const wanted = target->entity)
    {
        const Vec4 way = Minus(entity->position, target->shape.base);
        if (Dot(way, way) < self->freeLength * self->freeLength)
        {
            StateEntityMessage message;
            WorldMessage_Init(&message, kVehicleMsgAvatarBeingPushed);
            message.entity = body->entity;
            Send(wanted, &message);
            EntityNode* const node = wanted->node.parent;
            if (node && node->parent)
                Send(Entity_FromNode(node), &message);
        }
    }
    TurnAlong(body, Minus(aim, entity->position));

    Vec4 mouth = Add(Vec3_TransformNormal(entity->capsuleBase, entity->transform), entity->transform.r[3]);
    mouth.y += entity->modelScale * entity->capsuleHeight * entity->scaleZ * kRaised;
    if (self->strength < 0.0f && self->pusher)
        entityStateSuckOrBlow_UpdatePusherStrength(self, entity);
    if (LevelPusher* const pusher = self->pusher)
    {
        const float change = pusher->averageReach - self->freeFraction;
        if (std::fabs(change) > kLeastChange)
        {
            const float most = entity->frameTime * kRate;
            self->freeFraction += std::clamp(change, -most, most);
            self->freeLength = self->length * self->freeFraction;
        }
        pusher->placementChanged = 1;
        pusher->nextPosition = mouth;
        pusher->nextRotation = entity->rotation;
    }
    WindFunnelEffect* const funnels = self->funnels;
    const Vec4 direction = Vector3_MoveAlongYaw(Vec4{}, Facing(entity), 1.0f);
    funnels->center = mouth;
    funnels->axis = direction;
    funnels->funnelLength = self->freeLength * kFunnelLength;
    const float radius = Math_Remap(self->freeFraction, 0.0f, 1.0f, self->startRadius, self->endRadius);
    funnels->widening = std::sqrt(radius / funnels->nearRadius - 1.0f);
}

// 0x82472AD0
void entityStateSuckOrBlow_LateStep(Object* object, ActorBody*, Entity* entity, GameWorld* world)
{
    auto* const self = static_cast<EntityStateSuckOrBlow*>(object);
    constexpr float kStartRadius = 0.1f;
    if (self->pusher || self->phase)
        return;
    self->pusher = LevelPusher_Create(world->level, 0, 0.0f, self->length, self->startRadius * kStartRadius, self->endRadius,
                                       entity, entity->rigidBody, Vec4{}, Vec4{0.0f, 0.0f, 0.0f, 1.0f}, 0, 0, 0);
    self->pusher->nextStrength = self->strength;
    self->pusher->nextSpreads = self->spreadsPushed;
    self->pusher->nextIsActive = 1;
    self->freeFraction = 1.0f;
}

// 0x82472018
const ObjectClass* EntityStateSuckOrBlow_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateSuckOrBlow_GetSize, entityStateSuckOrBlow_Init,
                                                entityStateSuckOrBlow_Destroy, entityStateSuckOrBlow_HandleMessage,
                                                nullptr},
                                               entityStateSuckOrBlow_Step,
                                               entityStateSuckOrBlow_LateStep};
    return &objectClass;
}

namespace
{
constexpr int32_t kCalloutSuckedUp = 238; // avatarCalloutId_SuckedUp
constexpr int32_t kCalloutSuckedUpAnswer = 239;
constexpr int32_t kSuckUpSoundSlot = 4;

struct EntityStateSuckUp : ActorState
{
    int32_t afterState;           // 0x60, the state once nothing sucks at it
    int32_t tiltsWithGround;      // 0x64, set, it stands on the ground's slope
    int32_t soundPlaying;         // 0x68, set while its sound plays
    int32_t removedOnceSwallowed; // 0x6C, set, it's taken out once it's sucked in
    int32_t isOffPhysics;         // 0x70, set while it's off the physics
    float runSpeed;               // 0x74, how fast it runs from it
    uint8_t unk78[8];
    Vec4 suckedTo;          // 0x80, where it's sucked to
    int32_t wasSucked;      // 0x90, set once it's sucked
    int32_t suckedLastStep; // 0x94, and in the last step
    float suckForce;        // 0x98, how hard, by its mass
};
struct EntityStateSuckUpParams : ActorStateParams
{
    char afterState[0x40];        // 0xA8
    int32_t tiltsWithGround;      // 0xE8
    int32_t removedOnceSwallowed; // 0xEC
    AssetId sound;                // 0xF0
    float runSpeed;               // 0xF4
    float lowMass;                // 0xF8
    float lowMassForce;           // 0xFC
    float highMass;               // 0x100
    float highMassForce;          // 0x104
};
static_assert(sizeof(EntityStateSuckUpParams) == 0x108);

// Puts it back on the physics.
void ShowAgain(EntityStateSuckUp* self, ActorBody* body)
{
    if (!self->isOffPhysics)
        return;
    Entity* const entity = body->entity;
    Entity_ReturnToVisibleList(entity);
    Entity_ReturnToPhysicalList(entity, entity->savedQueryMask);
    actorBody_RemoveInvulnerability(body, 63);
    self->isOffPhysics = 0;
}
} // namespace

// 0x82473000. The Xbox gives its own 160 bytes.
void entityStateSuckUp_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateSuckUp);
    sizes->paramsSize = sizeof(EntityStateSuckUpParams);
}

// 0x82473088
int32_t entityStateSuckUp_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateSuckUp*>(object);
    const auto* const own = static_cast<const EntityStateSuckUpParams*>(params);
    ActorBody* const body = self->body;
    self->afterState = StateByName(own->afterState);
    self->tiltsWithGround = own->tiltsWithGround;
    self->removedOnceSwallowed = own->removedOnceSwallowed;
    self->runSpeed = own->runSpeed;
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    if (own->sound)
    {
        avatar_PlaySlotSound(body->entity, kSuckUpSoundSlot, &own->sound, nullptr, nullptr, 0);
        self->soundPlaying = 1;
    }
    SetFlag(body, kActorBodyFlagUnderSuckUpControl);
    self->suckForce = Math_Remap(body->entity->mass, own->lowMass, own->highMass, own->lowMassForce, own->highMassForce);
    return 1;
}

// 0x82473178
void entityStateSuckUp_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateSuckUp*>(object);
    ActorBody* const body = self->body;
    ShowAgain(self, body);
    if (self->soundPlaying)
        AudioEmitter_Release(&body->entity->soundSlots[kSuckUpSoundSlot].handle, true, 0);
    ClearFlag(body, kActorBodyFlagUnderSuckUpControl);
}

// 0x824733B0
void entityStateSuckUp_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntityStateSuckUp*>(object);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgAvatarMoveToPosition)
    {
        ShowAgain(self, body);
    }
    else if (type == kObjMsgAvatarSuckUpQuery)
    {
        auto* const query = static_cast<WorldMessageSuckUpQuery*>(message);
        self->suckedTo = query->suckPosition;
        self->wasSucked = 1;
        self->suckedLastStep = 1;
        query->isAccepted = 1;
        if (query->takesIt)
        {
            Entity_RunCallouts(entity, kCalloutSuckedUp, nullptr);
            query->callout = kCalloutSuckedUpAnswer;
            if (self->removedOnceSwallowed)
            {
                Entity_RemoveWithChildren(entity, 0);
            }
            else if (!self->isOffPhysics)
            {
                Entity_RemoveFromVisibleList(entity);
                Entity_RemoveFromPhysicalList(entity, true);
                actorBody_AddInvulnerability(body, 63);
                self->isOffPhysics = 1;
            }
        }
    }
    actorState_HandleMessage(object, message);
}

// 0x824731F8
void entityStateSuckUp_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateSuckUp*>(object);
    self->runTime += entity->frameTime;
    if (self->isOffPhysics)
        return;
    if (!self->suckedLastStep)
    {
        self->nextState = self->afterState;
        return;
    }
    float yaw;
    Vector3_ToYaw(&yaw, Minus(self->suckedTo, entity->position));
    const float angles[3] = {0.0f, yaw + kPi, 0.0f};
    Entity_SetWantedAngles(body->entity, angles);
    if (self->tiltsWithGround)
        actorBody_TiltWithGround(body);
    if (self->runSpeed > 0.0f)
        SetTarget(body, Vector3_MoveAlongYaw(Vec4{}, yaw, self->runSpeed));
    self->suckedLastStep = 0;
}

// 0x82473308
void entityStateSuckUp_LateStep(Object* object, ActorBody* body, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateSuckUp*>(object);
    const Entity* const own = body->entity;
    if (body->physicsKind != 1 || !self->wasSucked)
        return;
    const Vec4 force = Times(Vec3_Normalize(Minus(self->suckedTo, own->position)), self->suckForce);
    HavokRigidBody_ApplyForce(own->rigidBody, own->frameTime, &force);
}

// 0x82473018
const ObjectClass* EntityStateSuckUp_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateSuckUp_GetSize, entityStateSuckUp_Init,
                                                entityStateSuckUp_Destroy, entityStateSuckUp_HandleMessage, nullptr},
                                               entityStateSuckUp_Step,
                                               entityStateSuckUp_LateStep};
    return &objectClass;
}
