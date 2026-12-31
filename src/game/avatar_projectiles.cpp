#include "game/avatar_projectiles.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <new>

#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/thread_context.h"
#include "game/actor_physics.h"
#include "game/asset_handlers.h"
#include "game/avatar_buggy.h"
#include "game/avatar_callouts.h"
#include "game/avatar_effects.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/game_callback3.h"
#include "game/gruntbot_constraint.h"
#include "game/level_elements.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/net_actor_fields.h"
#include "game/net_message.h"
#include "game/object_grid.h"
#include "game/replay_recorder.h"
#include "game/replay_saving.h"
#include "game/scene_control_common.h"
#include "game/script_conditions.h"
#include "game/target_search.h"
#include "game/vehicle_block.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/world_part_fe8.h"
#include "game/world_query.h"

using namespace projectile;
using scene_control::Random;

namespace
{
constexpr int32_t kMsgHitByActor = 40;                         // objMsgId_Avatar_HitByActor
constexpr int32_t kMsgRustBallShouldExplode = 236;             // objMsgId_Banjo_Avatar_RustBallShouldExplode
constexpr int32_t kMsgActorFindAttackReaction = 82;            // objMsgId_Actor_FindAttackReaction
constexpr int32_t kMsgVehicleBlockProjectileExploded = 322;    // objMsgId_Banjo_VehicleBlock_ProjectileExploded
constexpr int32_t kVehicleType = 267;
constexpr int32_t kCalloutTimeOut = 76;
constexpr int32_t kCalloutHit = 77;
constexpr int32_t kCalloutDive = 96;
constexpr int32_t kCalloutFlight = 196;
constexpr int32_t kCalloutTrailFly = 245; // ClockworkKazooie's
constexpr int32_t kCalloutTurnOff = 247; // likewise, as it dives and as it's over
constexpr float kPi = 3.1415927f;
constexpr float kTwoPi = 6.2831855f;
constexpr float kDegree = 0.017453292f;
constexpr Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kUp{0.0f, 1.0f, 0.0f, 0.0f};

constexpr uint32_t kRecordUnmovable = 1;            // a CollisionContactRecord's flags: the other body can't move
constexpr uint32_t kRecordSliding = 4;
constexpr uint32_t kRecordFromPhysics = 0x800000;

struct EmpMessage : WorldMessage // objMsgId_Banjo_Avatar_HitByEMP, 16 bytes on the Xbox
{
    float duration;               // 0x04
    AvatarProjectile* projectile; // 0x08
    int32_t unk0C;                // 0x0C
};
struct ProjectileExplodedMessage : WorldMessage // objMsgId_Banjo_VehicleBlock_ProjectileExploded, 32 bytes on the Xbox
{
    alignas(16) Vec4 position; // 0x10, where
};

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Subtract(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 Scale(const Vec4& v, float scale)
{
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

// a + b * scale
Vec4 AddScaled(const Vec4& a, const Vec4& b, float scale)
{
    return Add(a, Scale(b, scale));
}

float Length(const Vec4& v)
{
    return std::sqrt(Dot3(v, v));
}

// An angle brought to 0 to 2 pi, and one brought to -pi to pi.
float WrapPositive(float angle)
{
    const float turns = angle * 0.15915494f;
    const float whole = static_cast<float>(std::nearbyint(static_cast<double>(turns) - 0.49999999));
    return static_cast<float>((static_cast<double>(turns) - whole) * 6.283185482025146);
}
float WrapNearest(float angle)
{
    const float turns = angle * 0.15915494f;
    const float whole = static_cast<float>(std::nearbyint(static_cast<double>(turns)));
    return static_cast<float>((static_cast<double>(turns) - whole) * 6.283185482025146);
}

// Each component from -1 up to 1, z drawn first.
Vec4 RandomDirection()
{
    const float z = Random() * 2.0f - 1.0f;
    const float y = Random() * 2.0f - 1.0f;
    const float x = Random() * 2.0f - 1.0f;
    return Vec4{x, y, z, 0.0f};
}

ProjectileNetFields* FieldsOf(const MultiplayerObject* net)
{
    return static_cast<ProjectileNetFields*>(net->fields);
}

template <typename T>
T* As(AvatarProjectile* projectile)
{
    return static_cast<T*>(projectile);
}
template <typename T>
T* As(Object* object)
{
    return reinterpret_cast<T*>(object);
}

// A class table the init class function fills.
AvatarProjectileClass MakeTable(void (*initClass)(AvatarProjectileClass*))
{
    AvatarProjectileClass table{};
    initClass(&table);
    return table;
}

// Port-only, for the classes whose own size step the Xbox shares with another class of the same size.
template <typename T, typename Params>
void SizesOf(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(T);
    sizes->paramsSize = sizeof(Params);
}

void StartFlight(AvatarProjectile* self)
{
    if (self->world)
        AvatarCallout_RunWithId(self->callouts, kCalloutFlight, AvatarCallout_RunKeepingEffects, nullptr, self, &self->flightEffects);
}

void EndFlight(AvatarProjectile* self)
{
    CalloutEffects_Stop(self, &self->flightEffects);
}

// Leaves where it was in previousPosition, unless PullBack kept that.
void KeepLast(AvatarProjectile* self, const Vec4& position)
{
    if (!self->keepsPreviousPosition)
        self->previousPosition = position;
    self->keepsPreviousPosition = 0;
}

void NoteVehicle(AvatarProjectile* self, Entity* entity)
{
    if (entity && entity->type == kVehicleType)
        self->hitVehicle = entity;
}

// Ends it the way it ended on its owner's machine: out of time, or where it hit.
void EndAsOwner(AvatarProjectile* self)
{
    if (self->ownerTimedOut)
    {
        entityAvatarProjectile_SetState(self, kProjectileStateTimedOut);
    }
    else if (self->ownerHit)
    {
        Entity_MoveToPosition(self, &self->ownerHitPosition, nullptr, 0, 0);
        self->hitPosition = self->ownerHitPosition;
        Entity_RunHitCallouts(self, &self->ownerHitPosition, &kUp);
        entityAvatarProjectile_SetState(self, kProjectileStateExploding);
    }
}
// The hit half of that for the ones that set their position themselves.
void MoveToOwnersHit(AvatarProjectile* self)
{
    SetPosition(self, self->ownerHitPosition);
    self->hitPosition = self->ownerHitPosition;
    Entity_RunHitCallouts(self, &self->ownerHitPosition, &kUp);
    EndFlight(self);
    entityAvatarProjectile_SetState(self, kProjectileStateExploding);
}

// Whether a contact of its own body counts, as Takes has it for a query's hit.
bool TakesContact(const AvatarProjectile* self, const CollisionContact& contact)
{
    if (contact.otherPart && self->firingBlock &&
        reinterpret_cast<const VehicleBlock*>(Caff_Pointer(contact.otherPart)) == self->firingBlock)
        return false;
    const auto* const entity = static_cast<const Entity*>(contact.otherEntity);
    return !entity || entityAvatarProjectile_CanHitEntity(self, entity, contact.point);
}

// Runs the function on its contacts and their records until it returns true.
template <typename Function>
void ForContacts(AvatarProjectile* self, Function function)
{
    const auto* const records = InlineArray_Begin<const CollisionContactRecord>(self->collisionInfo.records);
    const auto* const end = InlineArray_End<const CollisionContactRecord>(self->collisionInfo.records);
    for (const auto* record = records; record < end; ++record)
        if (function(InlineArray_Begin<const CollisionContact>(self->collisionInfo.contacts)[record - records], record->flags))
            return;
}

// The model of what it's fired from: its block's, else its vehicle's or avatar's.
ModelInstance* FiringModel(const AvatarProjectile* self)
{
    if (self->firingBlock)
        return self->firingBlock->model;
    return self->firedFrom ? reinterpret_cast<ModelInstance*>(self->firedFrom->model) : nullptr;
}

EffectInstance* FiringEffect(const AvatarProjectile* self, const char* name)
{
    if (!self->world->effectManager)
        return nullptr;
    const ModelInstance* const model = FiringModel(self);
    return model ? LocatorList_FindInstanceByName(&model->effects, name) : nullptr;
}

void SendFire(Entity* entity, float time)
{
    VehicleMessageFloat message{};
    WorldMessage_Init(&message, kVehicleMsgHitByFire);
    message.seconds = time;
    Send(entity, &message);
}

void TellBlockItExploded(AvatarProjectile* self)
{
    VehicleBlock* const block = self->firingBlock;
    if (!block)
        return;
    ProjectileExplodedMessage message{};
    WorldMessage_Init(&message, kMsgVehicleBlockProjectileExploded);
    message.position = self->position;
    block->objectClass->handleMessage(block, &message);
}

// Halfway up its target.
Vec4 TargetMiddle(const AvatarProjectile* self)
{
    Vec4 middle = self->target->shape.base;
    middle.y += self->target->shape.axis.y * 0.5f;
    return middle;
}

// Turns it toward the way, by gain times the gap and no faster than maxStep. Gives how far its yaw was off.
float TurnToward(AvatarProjectile* self, const Vec4& way, float maxStep, float gain)
{
    float current[3];
    Entity_GetWorldAngles(self, current);
    float pitch;
    float yaw;
    Vector3_ToPitchYaw(&pitch, &yaw, way);
    const float angles[3] = {Angle_EaseToward(current[0], pitch, 0.0f, maxStep, gain, self->frameTime),
                             Angle_EaseToward(current[1], yaw, 0.0f, maxStep, gain, self->frameTime), 0.0f};
    Entity_SetAngles(self, angles, 0);
    return current[1] - yaw;
}

// Its z axis, without its scale.
Vec4 Forward(const Entity* entity)
{
    return Scale(entity->transform.r[2], 1.0f / (entity->modelScale * entity->scaleZ));
}

// Ends it at the first hit since the last step that isn't on its own block, a little short of it. Without a block
// of its own it never does.
void StopAtHit(AvatarProjectile* self, float radius)
{
    constexpr float kLeastSpeedSq = 0.001f;
    constexpr float kBackOff = -0.5f; // kVehicleCameraFixedSettings + 92
    const Vec4 position = self->position;
    Vec4 point = kZero;
    bool hit = false;
    bool skipped = false;
    {
        Query query(self->world);
        query.IgnoreList(self);
        const int32_t count = query.Cast(self->previousPosition, position, radius);
        for (int32_t i = 0; i < count && !hit; ++i)
        {
            const CastHit& first = query.First(i);
            if (!self->firingBlock || HitsOwnBlock(self, first))
            {
                skipped = true;
                continue;
            }
            auto* const entity = static_cast<Entity*>(first.entity);
            Entity_RunHitCallouts(self, &first.position, &first.normal);
            point = first.position;
            NoteVehicle(self, entity);
            entityAvatarProjectile_SendMoodReaction(self, entity);
            hit = true;
        }
    }
    if (hit)
    {
        EndFlight(self);
        self->hitPosition = point;
        if (Dot3(self->flightVelocity, self->flightVelocity) > kLeastSpeedSq)
            self->hitPosition = AddScaled(point, Direction(self->flightVelocity), kBackOff);
        entityAvatarProjectile_SetState(self, kProjectileStateExploding);
    }
    else if (skipped)
    {
        PullBack(self, position);
    }
}
} // namespace

// Shared by several classes.

// 0x82414218
void entityAvatarProjectile_ForwardMessage(Object* object, void* message)
{
    entityAvatarProjectile_HandleMessage(object, message);
}

// 0x82415530
void entityAvatarProjectile_EndEffectsOnSceneEnd(Object* object, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type == kObjMsgSceneEnd)
        EndFlight(As<AvatarProjectile>(object));
    entityAvatarProjectile_HandleMessage(object, message);
}

// 0x824165F0
void entityAvatarProjectile_EndFlightEffects(AvatarProjectile* self)
{
    EndFlight(self);
}

// CitrusSlick

// 0x82411D98. The Xbox gives its own 3408 bytes.
void entityAvatarProjectileCitrusSlick_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ProjectileCitrusSlick);
    sizes->paramsSize = sizeof(ProjectileCitrusSlickParams);
}

// 0x82411EA0
int32_t entityAvatarProjectileCitrusSlick_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = As<ProjectileCitrusSlick>(object);
    const auto* const own = static_cast<const ProjectileCitrusSlickParams*>(params);
    self->hasReducedGrip = 0;
    self->unkD44 = own->unk264;
    self->slipTime = own->slipTime;
    self->gripLeft = own->gripLeft;
    return 1;
}

// 0x82411FC8. Asks what it newly touches to lose its grip; the Xbox doesn't check for a contact without an entity.
void entityAvatarProjectileCitrusSlick_ReduceGrip(ProjectileCitrusSlick* self)
{
    ForContacts(self, [self](const CollisionContact& contact, uint32_t flags) {
        auto* const entity = static_cast<Entity*>(contact.otherEntity);
        if (self->hasReducedGrip || (flags & kRecordUnmovable) || !TakesContact(self, contact) || !entity)
            return false;
        VehicleMessageGrip message{};
        WorldMessage_Init(&message, kVehicleMsgReduceGrip);
        message.duration = self->slipTime;
        message.grip = self->gripLeft;
        message.handled = 0;
        Send(entity, &message);
        if (message.handled)
        {
            if (!self->hasReducedGrip)
            {
                Entity_RunCalloutsAt(self, kCalloutHit, &contact.point);
                entityAvatarProjectile_SendMoodReaction(self, entity);
            }
            self->hasReducedGrip = 1;
        }
        return false;
    });
}

// 0x82411ED0
void entityAvatarProjectileCitrusSlick_StepBeforePhysics(AvatarProjectile* projectile)
{
    const Vec4 position = projectile->position;
    entityAvatarProjectileCitrusSlick_ReduceGrip(As<ProjectileCitrusSlick>(projectile));
    projectile->previousPosition = position;
}

// 0x82411F28
void entityAvatarProjectileCitrusSlick_StepFlight(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileCitrusSlick>(projectile);
    if (!self->hasReducedGrip)
        return;
    entityAvatarProjectile_SetState(self, kProjectileStateOver);
    self->hasReducedGrip = 0;
}

// 0x82411F70
void entityAvatarProjectileCitrusSlick_StepTimedOut(AvatarProjectile* self)
{
    Entity_RunCallouts(self, kCalloutTimeOut, nullptr);
    EndFlight(self);
    entityAvatarProjectile_SetState(self, kProjectileStateOver);
}

// 0x82411DF8
void entityAvatarProjectileCitrusSlick_InitClass(AvatarProjectileClass* objectClass)
{
    entityAvatarProjectile_InitClass(objectClass);
    objectClass->getSize = entityAvatarProjectileCitrusSlick_GetSize;
    objectClass->init = entityAvatarProjectileCitrusSlick_Init;
    objectClass->destroy = ObjectClass_DoNothing;
    objectClass->handleMessage = entityAvatarProjectile_ForwardMessage;
    objectClass->step = entityAvatarProjectile_Step;
    objectClass->stepAfterPhysics = entityAvatarProjectile_StepAfterPhysics;
    objectClass->stepFlightBeforePhysics = entityAvatarProjectileCitrusSlick_StepBeforePhysics;
    objectClass->stepFlight = entityAvatarProjectileCitrusSlick_StepFlight;
    objectClass->stepTimedOut = entityAvatarProjectileCitrusSlick_StepTimedOut;
}

// 0x82411DB0
const AvatarProjectileClass* EntityAvatarProjectileCitrusSlick_GetClass()
{
    static const AvatarProjectileClass objectClass = MakeTable(entityAvatarProjectileCitrusSlick_InitClass);
    return &objectClass;
}

// ClockworkKazooie

// 0x82412250. The Xbox gives its own 3456 bytes.
void EntityAvatarProjectileClockworkKazooie_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ProjectileClockworkKazooie);
    sizes->paramsSize = sizeof(ProjectileClockworkKazooieParams);
}

// 0x82412320
int32_t EntityAvatarProjectileClockworkKazooie_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = As<ProjectileClockworkKazooie>(object);
    const auto* const own = static_cast<const ProjectileClockworkKazooieParams*>(params);
    self->unkD40 = own->flightSettings[0];
    self->riseTime = own->flightSettings[1];
    self->approachSpeed = own->flightSettings[2];
    self->arrivalDistance = own->flightSettings[3];
    self->stopTime = own->flightSettings[4];
    self->diveSpeed = own->flightSettings[5];
    self->turnRate = own->turnRate * kDegree;
    self->unkD5C = own->unk27C;
    return 1;
}

// 0x82412378. It goes off once its target is gone.
void EntityAvatarProjectileClockworkKazooie_HandleMessage(Object* object, void* message)
{
    auto* const self = As<ProjectileClockworkKazooie>(object);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneEnd)
    {
        EndFlight(self);
    }
    else if (type == kObjMsgSceneTargetRemoved &&
             static_cast<const WorldMessageTargetRemoved*>(message)->target == self->target)
    {
        self->target = nullptr;
        if (self->state != kProjectileStateExploding)
            entityAvatarProjectile_SetState(self, kProjectileStateExploding);
    }
    entityAvatarProjectile_HandleMessage(object, message);
}

// 0x824136A0. The velocity that meets its target at speed diveSpeed; false, with it left alone, when none does.
bool EntityAvatarProjectileClockworkKazooie_AimDive(ProjectileClockworkKazooie* self)
{
    const Vec4 way = Subtract(TargetMiddle(self), self->position);
    const Vec4& target = self->target->entity->velocity;
    const float a = Dot3(target, target) - self->diveSpeed * self->diveSpeed;
    const float b = Dot3(way, target) * 2.0f;
    const float c = Dot3(way, way);
    const float discriminant = b * b - a * c * 4.0f;
    if (discriminant < 0.0f)
        return false;
    float time;
    if (a == 0.0f)
    {
        time = -(c / b);
    }
    else
    {
        const float root = std::sqrt(discriminant);
        const float inverse = 1.0f / (a * 2.0f);
        const float first = (root - b) * inverse;
        const float second = (-b - root) * inverse;
        time = first < second ? first : second;
        if (time < 0.0f)
        {
            time = time == second ? first : second;
            if (time < 0.0f)
                return false;
        }
    }
    self->flightVelocity = AddScaled(target, way, 1.0f / time);
    return true;
}

// 0x82412AA8. Phase 0: up, slowing under gravity.
void EntityAvatarProjectileClockworkKazooie_Rise(ProjectileClockworkKazooie* self)
{
    constexpr float kGravity = 19.6f;
    const float time = self->frameTime;
    const bool remote = IsRemote(self);
    if (!remote && !self->target)
    {
        entityAvatarProjectile_SetState(self, kProjectileStateExploding);
        return;
    }
    const Vec4 position = self->position;
    KeepLast(self, position);
    self->flightVelocity.y -= time * kGravity;
    if (remote)
        return;
    TurnToward(self, Subtract(TargetMiddle(self), position), kPi, 1.0f);
    SetPosition(self, AddScaled(position, self->flightVelocity, time));
    self->phaseTime += self->frameTime;
    if (self->phaseTime > self->riseTime)
    {
        self->phaseTime = 0.0f;
        self->phase = 1;
        Entity_RunCallouts(self, kCalloutTrailFly, nullptr);
    }
}

// 0x82412D00. Phase 1: circling its way to above the target, slower the further it's turned off it.
void EntityAvatarProjectileClockworkKazooie_Approach(ProjectileClockworkKazooie* self)
{
    constexpr float kAbove = 10.0f;
    constexpr float kCircleSpeed = 12.566371f;
    constexpr float kCircleSize = 0.5f;
    constexpr float kAcceleration = 80.0f;
    const float time = self->frameTime;
    if (IsRemote(self))
        return;
    if (!self->target)
    {
        entityAvatarProjectile_SetState(self, kProjectileStateExploding);
        return;
    }
    const Vec4 position = self->position;
    Vec4 target = TargetMiddle(self);
    target.y += kAbove;
    self->circleAngle = WrapPositive(time * kCircleSpeed + self->circleAngle);
    Vec4 yAxis;
    Entity_GetUpAxis(self, &yAxis);
    Vec4 xAxis;
    Entity_GetSideAxis(self, &xAxis);
    const float s = Math_PolynomialSin(self->circleAngle) * kCircleSize;
    const float c = Math_PolynomialCos(self->circleAngle) * kCircleSize;
    const Vec4 way = AddScaled(AddScaled(Direction(Subtract(target, position)), xAxis, s), yAxis, c);
    const float off = WrapNearest(TurnToward(self, way, self->turnRate, 10.0f));

    self->flightVelocity = AddScaled(self->flightVelocity, Forward(self), time * kAcceleration);
    const float top = (kPi - std::fabs(off)) * 0.31830987f * self->approachSpeed;
    if (Length(self->flightVelocity) > top)
        self->flightVelocity = Scale(Vec3_Normalize(self->flightVelocity), top);
    self->previousPosition = position;
    const Vec4 moved = AddScaled(position, self->flightVelocity, time);
    SetPosition(self, moved);
    if (Length(Subtract(moved, target)) < self->arrivalDistance)
        self->phase = 2;
}

// 0x824131D8. Phase 2: slowing to a stop, then off at the target.
void EntityAvatarProjectileClockworkKazooie_SlowDown(ProjectileClockworkKazooie* self)
{
    constexpr float kLeastSq = 0.000099999997f;
    constexpr float kLeastStep = 0.0099999998f;
    const float time = self->frameTime;
    if (IsRemote(self))
        return;
    if (!self->target)
    {
        entityAvatarProjectile_SetState(self, kProjectileStateExploding);
        return;
    }
    const Vec4 position = self->position;
    TurnToward(self, Subtract(TargetMiddle(self), position), kTwoPi, 10.0f);
    if (Length(self->flightVelocity) > 1.0f)
    {
        const Vec4 slow = Subtract(kZero, self->flightVelocity);
        const float speedSq = Dot3(slow, slow);
        const float step = time * 1.5f;
        if (speedSq > kLeastSq)
            self->flightVelocity = step * step * speedSq >= kLeastSq
                               ? AddScaled(self->flightVelocity, slow, step)
                               : AddScaled(self->flightVelocity, Vec3_Normalize(slow), kLeastStep);
        else
            self->flightVelocity = kZero;
        self->previousPosition = position;
        SetPosition(self, AddScaled(position, self->flightVelocity, time));
    }
    self->phaseTime += self->frameTime;
    if (self->phaseTime > self->stopTime)
    {
        EntityAvatarProjectileClockworkKazooie_AimDive(self);
        self->phase = 3;
        Entity_RunCallouts(self, kCalloutTurnOff, nullptr);
        Entity_RunCallouts(self, kCalloutDive, nullptr);
    }
}

// 0x824134E8. Phase 3: straight on.
void EntityAvatarProjectileClockworkKazooie_Dive(ProjectileClockworkKazooie* self)
{
    if (IsRemote(self))
        return;
    if (!self->target)
    {
        entityAvatarProjectile_SetState(self, kProjectileStateExploding);
        return;
    }
    const Vec4 position = self->position;
    TurnToward(self, self->flightVelocity, kTwoPi, 10.0f);
    self->previousPosition = position;
    SetPosition(self, AddScaled(position, self->flightVelocity, self->frameTime));
}

// 0x82412808
void EntityAvatarProjectileClockworkKazooie_StopAtHit(ProjectileClockworkKazooie* self)
{
    StopAtHit(self, 1.0f);
}

// 0x82412680. Without a target it goes off at once.
void EntityAvatarProjectileClockworkKazooie_StepLaunched(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileClockworkKazooie>(projectile);
    if (!IsRemote(self) && !self->target)
    {
        entityAvatarProjectile_SetState(self, kProjectileStateExploding);
        return;
    }
    self->phase = 0;
    self->phaseTime = 0.0f;
    Entity_PlayAnimEntry(self, Entity_PickAnim(self, "fly", nullptr));
    float angles[3];
    Entity_GetWorldAngles(self, angles);
    self->flightVelocity = Scale(Vector3_RotateByEulerXYZ(angles, kUp), self->flightSpeed);
    StartFlight(self);
    entityAvatarProjectile_SetState(self, kProjectileStateFlight);
}

// 0x82412408
void EntityAvatarProjectileClockworkKazooie_StepFlight(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileClockworkKazooie>(projectile);
    const bool remote = IsRemote(self);
    switch (self->phase)
    {
    case 0:
        EntityAvatarProjectileClockworkKazooie_Rise(self);
        break;
    case 1:
        EntityAvatarProjectileClockworkKazooie_Approach(self);
        break;
    case 2:
        EntityAvatarProjectileClockworkKazooie_SlowDown(self);
        break;
    case 3:
        EntityAvatarProjectileClockworkKazooie_Dive(self);
        break;
    default:
        break;
    }
    if (!remote)
        EntityAvatarProjectileClockworkKazooie_StopAtHit(self);
    else if (EntityAvatarProjectileNetObj* const net = Net(self))
        self->phase = FieldsOf(net)->subState.GetLocalValue();
    entityAvatarProjectile_UpdateWaterEntry(self);
    CalloutEffects_MoveToEntity(self, &self->flightEffects);
    if (!remote)
    {
        EntityAvatarProjectileNetObj* const net = Net(self);
        if (net && NetObj_IsLocal(net))
            NetField_SetIntInRange(&FieldsOf(net)->subState, self->phase);
    }
    if (self->ownerTimedOut)
        entityAvatarProjectile_SetState(self, kProjectileStateTimedOut);
    else if (self->ownerHit)
        MoveToOwnersHit(self);
}

// 0x824127B8
void EntityAvatarProjectileClockworkKazooie_LeaveState(AvatarProjectile* self, int32_t old, int32_t state)
{
    if (old == kProjectileStateFlight && state != kProjectileStateFlight)
        Entity_RunCallouts(self, kCalloutTurnOff, nullptr);
    entityAvatarProjectile_LeaveState(self, old, state);
}

// 0x82412268
const AvatarProjectileClass* EntityAvatarProjectileClockworkKazooie_GetClass()
{
    static const AvatarProjectileClass objectClass = MakeTable([](AvatarProjectileClass* table) {
        entityAvatarProjectile_InitClass(table);
        table->getSize = EntityAvatarProjectileClockworkKazooie_GetSize;
        table->init = EntityAvatarProjectileClockworkKazooie_Init;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = EntityAvatarProjectileClockworkKazooie_HandleMessage;
        table->leaveState = EntityAvatarProjectileClockworkKazooie_LeaveState;
        table->stepIdle = entityAvatarProjectile_EndFlightEffects;
        table->stepLaunched = EntityAvatarProjectileClockworkKazooie_StepLaunched;
        table->stepFlight = EntityAvatarProjectileClockworkKazooie_StepFlight;
    });
    return &objectClass;
}

// Egg

// 0x82413800. The Xbox gives its own 3440 bytes.
void entityAvatarProjectileEgg_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ProjectileEgg);
    sizes->paramsSize = sizeof(ProjectileEggParams);
}

// 0x82413908
int32_t entityAvatarProjectileEgg_Init(Object* object, const ObjCreateParams* params)
{
    As<ProjectileEgg>(object)->radius = static_cast<const ProjectileEggParams*>(params)->radius;
    return 1;
}

// 0x82413920. Launched, it gets a random rotation, and a random axis to spin about 8 to 12 times a second either way.
void entityAvatarProjectileEgg_EnterState(AvatarProjectile* projectile, int32_t state, int32_t old)
{
    constexpr float kLeastSpin = 50.265484f;
    constexpr float kSpinRange = 25.13274f;
    auto* const self = As<ProjectileEgg>(projectile);
    if (state == kProjectileStateFlight)
    {
        self->launchTime = self->world->clock.time;
        float s;
        float c;
        Math_SinCos(Random() * kPi, &s, &c);
        self->startRotation = Scale(Vec3_Normalize(RandomDirection()), s);
        self->startRotation.w = c;
        self->spin = Vec3_Normalize(RandomDirection());
        Random();
        const bool backward = static_cast<int32_t>(g_randomSeed) <= 0;
        const float spin = Random() * kSpinRange + kLeastSpin;
        self->spin.w = backward ? -spin : spin;
        StartFlight(self);
    }
    entityAvatarProjectile_EnterState(self, state, old);
}

// 0x82414030
void entityAvatarProjectileEgg_HitEntity(AvatarProjectile* self, Entity* entity, const CastHit* hit,
                                      const Array*, int32_t)
{
    const Vec4 velocity = self->velocity;
    Entity_RunHitCallouts(self, &hit->position, &hit->normal);
    void* body = nullptr;
    entityAvatarProjectile_AddHitContact(self, entity, &velocity, self->damageScale, hit, self->contactFlags, &body);
    if (!g_isOnline)
        RigidBody_PushAtPoint(body ? body : hit->body, &hit->position, &velocity, self->damage, kXboxFrameTime);
    entityAvatarProjectile_SendMoodReaction(self, entity);
    EndFlight(self);
}

// 0x82413E30. What it hit since the last step.
void entityAvatarProjectileEgg_CheckHit(ProjectileEgg* self)
{
    const Vec4 position = self->position;
    bool skipped = false;
    {
        Query query(self->world);
        query.IgnoreList(self);
        const int32_t count = query.Cast(self->previousPosition, position, self->radius);
        if (!count)
            entityAvatarProjectile_UpdateWaterEntry(self);
        for (int32_t i = 0; i < count; ++i)
        {
            const CastHit& hit = query.First(i);
            if (Takes(self, hit))
            {
                entityAvatarProjectileEgg_HitEntity(self, HitEntity(query.entry->results[i]), &hit, nullptr, 1);
                entityAvatarProjectile_SetState(self, kProjectileStateOver);
                break;
            }
            skipped = true;
        }
    }
    if (skipped)
        PullBack(self, position);
}

// 0x82413C20
void entityAvatarProjectileEgg_StepFlight(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileEgg>(projectile);
    float s;
    float c;
    Math_SinCos((self->world->clock.time - self->launchTime) * self->spin.w * 0.5f, &s, &c);
    const Vec4 spin{self->spin.x * s, self->spin.y * s, self->spin.z * s, c};
    self->rotation = Quat_Normalize(Quat_Multiply(self->startRotation, spin));
    self->wantedRotation = self->rotation;
    self->hasTransform = 0;
    Entity_UpdateTransform(self);

    const Vec4 position = self->position;
    SetPosition(self, AddScaled(position, self->velocity, self->frameTime));
    KeepLast(self, position);
    entityAvatarProjectileEgg_CheckHit(self);
    CalloutEffects_MoveToEntity(self, &self->flightEffects);
}

// 0x82413860
void entityAvatarProjectileEgg_InitClass(AvatarProjectileClass* objectClass)
{
    entityAvatarProjectile_InitClass(objectClass);
    objectClass->getSize = entityAvatarProjectileEgg_GetSize;
    objectClass->init = entityAvatarProjectileEgg_Init;
    objectClass->destroy = ObjectClass_DoNothing;
    objectClass->handleMessage = entityAvatarProjectile_EndEffectsOnSceneEnd;
    objectClass->step = entityAvatarProjectile_Step;
    objectClass->stepAfterPhysics = entityAvatarProjectile_StepAfterPhysics;
    objectClass->enterState = entityAvatarProjectileEgg_EnterState;
    objectClass->stepIdle = entityAvatarProjectile_EndFlightEffects;
    objectClass->stepLaunched = entityAvatarProjectile_StepLaunched;
    objectClass->stepFlight = entityAvatarProjectileEgg_StepFlight;
    objectClass->hitEntity = entityAvatarProjectileEgg_HitEntity;
}

// 0x82413818
const AvatarProjectileClass* EntityAvatarProjectileEgg_GetClass()
{
    static const AvatarProjectileClass objectClass = MakeTable(entityAvatarProjectileEgg_InitClass);
    return &objectClass;
}

// Emp

// 0x824140F0. The Xbox gives its own 3408 bytes, and the laser uses it too.
void entityAvatarProjectileEmp_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ProjectileEmp);
    sizes->paramsSize = sizeof(ProjectileEmpParams);
}

// 0x824141F8
int32_t entityAvatarProjectileEmp_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = As<ProjectileEmp>(object);
    const auto* const own = static_cast<const ProjectileEmpParams*>(params);
    self->empDuration = own->empDuration;
    self->cue = own->cue;
    return 1;
}

// 0x824143D8. Its explosion reached the entity.
void entityAvatarProjectileEmp_SendHitByEmp(Entity* entity, Entity* owner)
{
    auto* const self = static_cast<ProjectileEmp*>(owner);
    EmpMessage message{};
    WorldMessage_Init(&message, kVehicleMsgHitByEMP);
    message.duration = self->empDuration;
    message.projectile = self;
    message.unk0C = 0;
    Send(entity, &message);
    entityAvatarProjectile_SendMoodReaction(self, entity);
}

// 0x82414220
void entityAvatarProjectileEmp_StepLaunched(AvatarProjectile* self)
{
    constexpr uint32_t kExplosionFlags = 0x100080;
    self->explosion.reachOverride = entityAvatarProjectileEmp_SendHitByEmp;
    self->explosion.queryFlags = kExplosionFlags;
    self->explosion.contactFlags &= ~0x10u;
    entityAvatarProjectile_SetState(self, kProjectileStateFlight);
}

// 0x82414260
void entityAvatarProjectileEmp_StepFlight(AvatarProjectile* projectile)
{
    constexpr int32_t kParamDuration = 7;
    constexpr int32_t kParamRadius = 10;
    auto* const self = As<ProjectileEmp>(projectile);
    self->hitPosition = self->position;
    Entity_RunCallouts(self, kCalloutHit, nullptr);
    if (EffectInstance* const pulse = FiringEffect(self, "empPulse"))
    {
        const float time = self->explosion.duration;
        pulse->SetParameter(kParamRadius, std::bit_cast<uint32_t>(self->explosion.endRadius));
        pulse->SetParameter(kParamDuration, std::bit_cast<uint32_t>(time));
    }
    if (self->cue)
        World_PlayCue(self->world, &self->cue, &self->position, nullptr, 1.0f);
    entityAvatarProjectile_SetState(self, kProjectileStateExploding);
}

// 0x82414380
void entityAvatarProjectileEmp_StepExploding(AvatarProjectile* self)
{
    if (!self->explosion.isRunning || Explosion_Step(&self->explosion))
        entityAvatarProjectile_SetState(self, kProjectileStateOver);
}

// 0x82414150
void entityAvatarProjectileEmp_InitClass(AvatarProjectileClass* objectClass)
{
    entityAvatarProjectile_InitClass(objectClass);
    objectClass->getSize = entityAvatarProjectileEmp_GetSize;
    objectClass->init = entityAvatarProjectileEmp_Init;
    objectClass->destroy = ObjectClass_DoNothing;
    objectClass->handleMessage = entityAvatarProjectile_ForwardMessage;
    objectClass->stepLaunched = entityAvatarProjectileEmp_StepLaunched;
    objectClass->stepFlight = entityAvatarProjectileEmp_StepFlight;
    objectClass->stepExploding = entityAvatarProjectileEmp_StepExploding;
}

// 0x82414108
const AvatarProjectileClass* EntityAvatarProjectileEmp_GetClass()
{
    static const AvatarProjectileClass objectClass = MakeTable(entityAvatarProjectileEmp_InitClass);
    return &objectClass;
}

// Freezeezy

namespace
{
// Inlined: its effect, going the way it came from.
Effect* SpawnTrail(ProjectileFreezeezy* self)
{
    const Vec4 position = self->position;
    const Vec4 back = Scale(Forward(self), -1.0f);
    return World_SpawnEffect(self->world, &self->trailAsset, &position, -1.0f, &back, nullptr, nullptr, nullptr);
}

// Inlined: switches its effect off, if it's on.
void StopTrail(ProjectileFreezeezy* self)
{
    if (self->trailEffect && self->trailEffect->isActive)
        Effect_Deactivate(self->trailEffect);
}
} // namespace

// 0x82414450. The Xbox gives its own 3408 bytes, and the torpedile uses it too.
void entityAvatarProjectileFreezeezy_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ProjectileFreezeezy);
    sizes->paramsSize = sizeof(ProjectileFreezeezyParams);
}

// 0x82414568
int32_t entityAvatarProjectileFreezeezy_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = As<ProjectileFreezeezy>(object);
    const auto* const own = static_cast<const ProjectileFreezeezyParams*>(params);
    self->trailEffect = nullptr;
    self->trailAsset = own->trailAsset;
    self->freezeTime = own->freezeTime;
    self->contactFlags |= 0x200;
    g_freezeDuration = own->freezeTime;
    g_refreezeDelay = own->refreezeDelay;
    return 1;
}

// 0x824145B0
void entityAvatarProjectileFreezeezy_HandleMessage(Object* object, void* message)
{
    auto* const self = As<ProjectileFreezeezy>(object);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneBegin)
    {
        self->trailEffect = SpawnTrail(self);
        if (self->world->effectManager && self->trailEffect)
            Effect_Deactivate(self->trailEffect);
    }
    else if (type == kObjMsgSceneEnd && self->trailEffect)
    {
        EffectManager_RemoveEffect(self->world->effectManager, self->trailEffect);
        self->trailEffect = nullptr;
    }
    entityAvatarProjectile_HandleMessage(object, message);
}

// 0x82414710
void entityAvatarProjectileFreezeezy_EnterState(AvatarProjectile* projectile, int32_t state, int32_t old)
{
    auto* const self = As<ProjectileFreezeezy>(projectile);
    if (state == kProjectileStateFlight && !self->trailEffect)
        self->trailEffect = SpawnTrail(self);
    entityAvatarProjectile_EnterState(self, state, old);
}

// 0x82414A98
void entityAvatarProjectileFreezeezy_StepIdle(AvatarProjectile* projectile)
{
    StopTrail(As<ProjectileFreezeezy>(projectile));
}

// 0x82414A38
void entityAvatarProjectileFreezeezy_StepLaunched(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileFreezeezy>(projectile);
    if (Effect* const trail = self->trailEffect)
    {
        trail->placedPosition = self->position;
        Effect_Activate(trail);
    }
    entityAvatarProjectile_SetState(self, kProjectileStateFlight);
}

// 0x82414D38
void entityAvatarProjectileFreezeezy_HitEntity(AvatarProjectile* projectile, Entity* entity,
                                            const CastHit* hit, const Array*, int32_t first)
{
    auto* const self = As<ProjectileFreezeezy>(projectile);
    if (!IsLocal(self))
        return;
    const Vec4 velocity = self->velocity;
    if (first)
        Entity_RunHitCallouts(self, &hit->position, &hit->normal);
    entityAvatarProjectile_AddHitContact(self, entity, &velocity, self->damageScale, hit, self->contactFlags, nullptr);
    StopTrail(self);
    VehicleMessageFreeze message{};
    WorldMessage_Init(&message, kVehicleMsgFreeze);
    message.duration = self->freezeTime;
    message.refreezeDelay = self->refreezeDelay;
    message.block = reinterpret_cast<VehicleBlock*>(Caff_Pointer(hit->part));
    message.notifiesRemotes = 1;
    Send(entity, &message);
    entityAvatarProjectile_SendMoodReaction(self, entity);
}

// 0x82414B18. Everything it hit since the last step.
void entityAvatarProjectileFreezeezy_CheckHits(ProjectileFreezeezy* self)
{
    constexpr float kRadius = 0.30000001f;
    const Vec4 position = self->position;
    bool hit = false;
    bool skipped = false;
    {
        Query query(self->world);
        query.IgnoreList(self);
        const int32_t count = query.Cast(self->previousPosition, position, kRadius);
        for (int32_t i = 0; i < count; ++i)
        {
            const CastHit& first = query.First(i);
            if (!Takes(self, first))
            {
                skipped = true;
                continue;
            }
            entityAvatarProjectileFreezeezy_HitEntity(self, HitEntity(query.entry->results[i]), &first, nullptr, !hit);
            hit = true;
        }
    }
    if (hit)
    {
        StopTrail(self);
        entityAvatarProjectile_SetState(self, kProjectileStateExploding);
    }
    else if (skipped)
    {
        PullBack(self, position);
    }
}

// 0x82414838
void entityAvatarProjectileFreezeezy_StepFlight(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileFreezeezy>(projectile);
    const bool remote = IsRemote(self);
    const Vec4 position = self->position;
    KeepLast(self, position);
    SetPosition(self, AddScaled(position, self->flightVelocity, self->frameTime));
    if (!remote)
        entityAvatarProjectileFreezeezy_CheckHits(self);
    entityAvatarProjectile_UpdateWaterEntry(self);
    if (self->trailEffect)
        self->trailEffect->placedPosition = self->position;
    EndAsOwner(self);
}

// 0x82414AB8
void entityAvatarProjectileFreezeezy_StepTimedOut(AvatarProjectile* projectile)
{
    StopTrail(As<ProjectileFreezeezy>(projectile));
    entityAvatarProjectile_StepTimedOut(projectile);
}

// 0x824144B0
void entityAvatarProjectileFreezeezy_InitClass(AvatarProjectileClass* objectClass)
{
    entityAvatarProjectile_InitClass(objectClass);
    objectClass->getSize = entityAvatarProjectileFreezeezy_GetSize;
    objectClass->init = entityAvatarProjectileFreezeezy_Init;
    objectClass->destroy = ObjectClass_DoNothing;
    objectClass->handleMessage = entityAvatarProjectileFreezeezy_HandleMessage;
    objectClass->enterState = entityAvatarProjectileFreezeezy_EnterState;
    objectClass->stepIdle = entityAvatarProjectileFreezeezy_StepIdle;
    objectClass->stepLaunched = entityAvatarProjectileFreezeezy_StepLaunched;
    objectClass->stepFlight = entityAvatarProjectileFreezeezy_StepFlight;
    objectClass->stepTimedOut = entityAvatarProjectileFreezeezy_StepTimedOut;
    objectClass->hitEntity = entityAvatarProjectileFreezeezy_HitEntity;
}

// 0x82414468
const AvatarProjectileClass* EntityAvatarProjectileFreezeezy_GetClass()
{
    static const AvatarProjectileClass objectClass = MakeTable(entityAvatarProjectileFreezeezy_InitClass);
    return &objectClass;
}

// Grenade

// 0x82415408. The Xbox gives its own 3408 bytes, and the liquid squirter uses it too.
void entityAvatarProjectileGrenade_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ProjectileGrenade);
    sizes->paramsSize = sizeof(ProjectileGrenadeParams);
}

// 0x82415510
int32_t entityAvatarProjectileGrenade_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = As<ProjectileGrenade>(object);
    self->hasGoneOff = 0;
    self->maxBounces = static_cast<const ProjectileGrenadeParams*>(params)->maxBounces;
    return 1;
}

// 0x824157D0. Its explosion reached the entity.
void entityAvatarProjectileGrenade_OnReach(Entity* entity, Entity* owner)
{
    entityAvatarProjectile_SendMoodReaction(static_cast<AvatarProjectile*>(owner), entity);
}

// 0x82415588
void entityAvatarProjectileGrenade_StepLaunched(AvatarProjectile* self)
{
    self->explosion.onReach = entityAvatarProjectileGrenade_OnReach;
    entityAvatarProjectile_SetState(self, kProjectileStateFlight);
}

// 0x824155A8. Launched, it tumbles at random.
void entityAvatarProjectileGrenade_EnterState(AvatarProjectile* projectile, int32_t state, int32_t old)
{
    constexpr float kSpin = 37.699112f;
    auto* const self = As<ProjectileGrenade>(projectile);
    if (state == kProjectileStateFlight)
    {
        const float z = Random() * (kSpin * 2.0f) - kSpin;
        const float y = Random() * (kSpin * 2.0f) - kSpin;
        const float x = Random() * (kSpin * 2.0f) - kSpin;
        const Vec4 spin{x, y, z, 0.0f};
        hkpRigidBody_setAngularVelocity(self->rigidBody, &spin);
        self->bounceCount = 0;
        StartFlight(self);
    }
    else if (state == kProjectileStateExploding)
    {
        EndFlight(self);
        Entity_RunHitCallouts(self, &self->hitPosition, &kZero);
    }
    entityAvatarProjectile_EnterState(self, state, old);
}

// 0x824157E0. It goes off on something new, or as a contact brings its bounces, one a step at most, to maxBounces.
void entityAvatarProjectileGrenade_CheckContacts(ProjectileGrenade* self)
{
    bool counted = false;
    ForContacts(self, [self, &counted](const CollisionContact& contact, uint32_t flags) {
        if (flags & kRecordUnmovable)
        {
            if ((flags & kRecordSliding) || counted)
                return false;
            if (++self->bounceCount != self->maxBounces)
            {
                counted = true;
                return false;
            }
        }
        else if (!TakesContact(self, contact))
        {
            return false;
        }
        NoteVehicle(self, static_cast<Entity*>(contact.otherEntity));
        self->hasGoneOff = 1;
        return true;
    });
}

// 0x82415738
void entityAvatarProjectileGrenade_StepBeforePhysics(AvatarProjectile* projectile)
{
    const Vec4 position = projectile->position;
    if (!IsRemote(projectile))
        entityAvatarProjectileGrenade_CheckContacts(As<ProjectileGrenade>(projectile));
    projectile->previousPosition = position;
}

// 0x82416600. The mumbo bombo's too.
void entityAvatarProjectileGrenade_StepFlight(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileMumboBombo>(projectile);
    if (self->hasGoneOff)
    {
        self->hitPosition = self->position;
        entityAvatarProjectile_SetState(self, kProjectileStateExploding);
        self->hasGoneOff = 0;
    }
    EndAsOwner(self);
    CalloutEffects_MoveToEntity(self, &self->flightEffects);
}

// 0x82415468
void entityAvatarProjectileGrenade_InitClass(AvatarProjectileClass* objectClass)
{
    entityAvatarProjectile_InitClass(objectClass);
    objectClass->getSize = entityAvatarProjectileGrenade_GetSize;
    objectClass->init = entityAvatarProjectileGrenade_Init;
    objectClass->destroy = ObjectClass_DoNothing;
    objectClass->handleMessage = entityAvatarProjectile_EndEffectsOnSceneEnd;
    objectClass->enterState = entityAvatarProjectileGrenade_EnterState;
    objectClass->stepFlightBeforePhysics = entityAvatarProjectileGrenade_StepBeforePhysics;
    objectClass->stepIdle = entityAvatarProjectile_EndFlightEffects;
    objectClass->stepLaunched = entityAvatarProjectileGrenade_StepLaunched;
    objectClass->stepFlight = entityAvatarProjectileGrenade_StepFlight;
}

// 0x82415420
const AvatarProjectileClass* EntityAvatarProjectileGrenade_GetClass()
{
    static const AvatarProjectileClass objectClass = MakeTable(entityAvatarProjectileGrenade_InitClass);
    return &objectClass;
}

// GruntbotSpawner

// 0x82415928. The Xbox gives its own 3424 bytes.
void EntityAvatarProjectileGruntbotSpawner_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ProjectileGruntbotSpawner);
    sizes->paramsSize = sizeof(ProjectileGruntbotSpawnerParams);
}

// 0x824159F0
int32_t EntityAvatarProjectileGruntbotSpawner_Init(Object* object, const ObjCreateParams* params)
{
    constexpr uint32_t kCapacity = 10;
    auto* const self = As<ProjectileGruntbotSpawner>(object);
    InlineArray_Init(&self->objectAssets, sizeof(AssetId), kCapacity, 0);
    for (const AssetId id : static_cast<const ProjectileGruntbotSpawnerParams*>(params)->objectAssets)
        if (id)
            *static_cast<AssetId*>(InlineArray_Push(&self->objectAssets)) = id;
    return 1;
}

// 0x82415A58
void EntityAvatarProjectileGruntbotSpawner_Destroy(Object* object)
{
    InlineArray_Free(&As<ProjectileGruntbotSpawner>(object)->objectAssets);
}

// 0x82415A60
void EntityAvatarProjectileGruntbotSpawner_StepTimedOut(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileGruntbotSpawner>(projectile);
    const auto pick = static_cast<int32_t>(Random() * static_cast<float>(self->objectAssets.count));
    const AssetId* const id = InlineArray_Begin<const AssetId>(self->objectAssets) + pick;
    const Vec4 position = self->position;
    float angles[3];
    Entity_GetWorldAngles(self, angles);
    World_SpawnObjectFromAssetUnscaled(self->world, &position, angles, id, nullptr, nullptr, 0, 0, 0);
    entityAvatarProjectile_SetState(self, kProjectileStateOver);
}

// 0x82415940
const AvatarProjectileClass* EntityAvatarProjectileGruntbotSpawner_GetClass()
{
    static const AvatarProjectileClass objectClass = MakeTable([](AvatarProjectileClass* table) {
        entityAvatarProjectile_InitClass(table);
        table->getSize = EntityAvatarProjectileGruntbotSpawner_GetSize;
        table->init = EntityAvatarProjectileGruntbotSpawner_Init;
        table->destroy = EntityAvatarProjectileGruntbotSpawner_Destroy;
        table->handleMessage = entityAvatarProjectile_ForwardMessage;
        table->stepTimedOut = EntityAvatarProjectileGruntbotSpawner_StepTimedOut;
    });
    return &objectClass;
}

// Laser

// 0x82415C10
int32_t EntityAvatarProjectileLaser_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = As<ProjectileLaser>(object);
    const auto* const own = static_cast<const ProjectileLaserParams*>(params);
    self->maxLength = own->maxLength;
    self->reachedLength = own->maxLength;
    self->burnTime = own->burnTime;
    return 1;
}

// 0x82415C38
void EntityAvatarProjectileLaser_HandleMessage(Object* object, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type == kMsgActorFindAttackReaction)
    {
        auto* const find = static_cast<AttackReactionMessage*>(message);
        if (!find->isAnswered && find->source->hitter == As<Entity>(object))
        {
            find->isAnswered = 1;
            find->reaction = 1;
        }
    }
    entityAvatarProjectile_HandleMessage(object, message);
}

// 0x82415C70. It burns what fires it, too.
void EntityAvatarProjectileLaser_StepLaunched(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileLaser>(projectile);
    if (self->firedFrom)
        SendFire(self->firedFrom, self->burnTime);
    entityAvatarProjectile_SetState(self, kProjectileStateFlight);
}

// 0x82415E28. Burns everything along the way, the last result first.
void EntityAvatarProjectileLaser_BurnAlongBeam(ProjectileLaser* self)
{
    const Vec4 velocity = self->velocity;
    const Vec4 from = self->position;
    Vec4 to = AddScaled(from, Vec3_Normalize(velocity), self->reachedLength);
    Query query(self->world);
    query.IgnoreList(self);
    if (!WorldQuery_CastRayAllHits(query.entry, &from, &to))
        return;
    for (int32_t i = query.entry->resultCount - 1; i >= 0; --i)
    {
        const CastHit& hit = query.First(i);
        if (!Takes(self, hit))
            continue;
        Entity* const entity = HitEntity(query.entry->results[i]);
        SetPosition(self, hit.position);
        Entity_RunHitCallouts(self, &hit.position, &hit.normal);
        entityAvatarProjectile_AddHitContact(self, entity, &velocity, self->damageScale, &hit, self->contactFlags, nullptr);
        entityAvatarProjectile_SendMoodReaction(self, entity);
        TellBlockItExploded(self);
        SendFire(entity, self->burnTime);
    }
}

// 0x82415CE8
void EntityAvatarProjectileLaser_StepFlight(AvatarProjectile* projectile)
{
    constexpr int32_t kParamBeamLength = 4;
    constexpr int32_t kParamDuration = 7;
    constexpr int32_t kLawFirearms = 1746;
    auto* const self = As<ProjectileLaser>(projectile);
    self->reachedLength = self->maxLength;
    EntityAvatarProjectileLaser_BurnAlongBeam(self);
    if (EffectInstance* const beam = FiringEffect(self, "laserBeam"))
    {
        beam->SetParameter(kParamBeamLength, std::bit_cast<uint32_t>(self->reachedLength));
        beam->SetParameter(kParamDuration, std::bit_cast<uint32_t>(self->frameTime * 5.0f));
    }
    entityAvatarProjectile_SetState(self, kProjectileStateExploding);
    if (!self->firingBlock)
        return;
    Entity* const rider = Vehicle_GetDriverSeatRider(self->firingBlock->vehicle);
    if (rider && World_GetLocalPlayerActor(rider->world) == rider)
        Entity_ReportCrime(kLawFirearms, rider, 0, 0, rider->targetBox);
}

// 0x82415B58
const AvatarProjectileClass* EntityAvatarProjectileLaser_GetClass()
{
    static const AvatarProjectileClass objectClass = MakeTable([](AvatarProjectileClass* table) {
        entityAvatarProjectile_InitClass(table);
        table->getSize = SizesOf<ProjectileLaser, ProjectileLaserParams>;
        table->init = EntityAvatarProjectileLaser_Init;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = EntityAvatarProjectileLaser_HandleMessage;
        table->stepLaunched = EntityAvatarProjectileLaser_StepLaunched;
        table->stepFlight = EntityAvatarProjectileLaser_StepFlight;
    });
    return &objectClass;
}

// LiquidSquirter, an egg's fields and init step.

// 0x82416270. Wets the first thing it hit since the last step.
void EntityAvatarProjectileLiquidSquirter_CheckHit(ProjectileEgg* self)
{
    const Vec4 velocity = self->velocity;
    Query query(self->world);
    query.IgnoreList(self);
    if (!query.Cast(self->previousPosition, self->position, self->radius))
        return;
    const CastHit& hit = query.First(0);
    RigidBody_PushAtPoint(hit.body, &hit.position, &velocity, self->damageScale, kXboxFrameTime);
    entityAvatarProjectile_AddHitContact(self, HitEntity(query.entry->results[0]), &velocity, self->damage, &hit, self->contactFlags, nullptr);
    TellBlockItExploded(self);
    entityAvatarProjectile_SetState(self, kProjectileStateOver);
}

// 0x82416180
void EntityAvatarProjectileLiquidSquirter_StepFlight(AvatarProjectile* projectile)
{
    const Vec4 position = projectile->position;
    SetPosition(projectile, AddScaled(position, projectile->velocity, projectile->frameTime));
    projectile->previousPosition = position;
    const Vec4 moved = projectile->position;
    EntityAvatarProjectileLiquidSquirter_CheckHit(As<ProjectileEgg>(projectile));
    projectile->previousPosition = moved;
}

// 0x824160D0
const AvatarProjectileClass* EntityAvatarProjectileLiquidSquirter_GetClass()
{
    static const AvatarProjectileClass objectClass = MakeTable([](AvatarProjectileClass* table) {
        entityAvatarProjectile_InitClass(table);
        table->getSize = SizesOf<ProjectileEgg, ProjectileEggParams>;
        table->init = entityAvatarProjectileEgg_Init;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = entityAvatarProjectile_ForwardMessage;
        table->stepFlight = EntityAvatarProjectileLiquidSquirter_StepFlight;
    });
    return &objectClass;
}

// MumboBombo

// 0x824163C8. The Xbox gives its own 3408 bytes.
void EntityAvatarProjectileMumboBombo_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ProjectileMumboBombo);
    sizes->paramsSize = sizeof(AvatarProjectileParams);
}

// 0x82416498
int32_t EntityAvatarProjectileMumboBombo_Init(Object* object, const ObjCreateParams*)
{
    As<ProjectileMumboBombo>(object)->hasGoneOff = 0;
    return 1;
}

// 0x824164B0
void EntityAvatarProjectileMumboBombo_EnterState(AvatarProjectile* self, int32_t state, int32_t old)
{
    if (state == kProjectileStateFlight)
    {
        StartFlight(self);
    }
    else if (state == kProjectileStateExploding)
    {
        EndFlight(self);
        Entity_RunHitCallouts(self, &self->hitPosition, &kZero);
    }
    entityAvatarProjectile_EnterState(self, state, old);
}

// 0x824166F0. It goes off on the last of its new contacts with flag 0x800000 that counts.
void EntityAvatarProjectileMumboBombo_CheckContacts(ProjectileMumboBombo* self)
{
    const CollisionContact* found = nullptr;
    ForContacts(self, [self, &found](const CollisionContact& contact, uint32_t flags) {
        if ((flags & kRecordFromPhysics) && !(flags & kRecordUnmovable) && TakesContact(self, contact))
            found = &contact;
        return false;
    });
    if (!found)
        return;
    auto* const entity = static_cast<Entity*>(found->otherEntity);
    NoteVehicle(self, entity);
    entityAvatarProjectile_SendMoodReaction(self, entity);
    self->hasGoneOff = 1;
}

// 0x82416548
void EntityAvatarProjectileMumboBombo_StepBeforePhysics(AvatarProjectile* projectile)
{
    const Vec4 position = projectile->position;
    if (!IsRemote(projectile))
        EntityAvatarProjectileMumboBombo_CheckContacts(As<ProjectileMumboBombo>(projectile));
    projectile->previousPosition = position;
}

// 0x824163E0
const AvatarProjectileClass* EntityAvatarProjectileMumboBombo_GetClass()
{
    static const AvatarProjectileClass objectClass = MakeTable([](AvatarProjectileClass* table) {
        entityAvatarProjectile_InitClass(table);
        table->getSize = EntityAvatarProjectileMumboBombo_GetSize;
        table->init = EntityAvatarProjectileMumboBombo_Init;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = entityAvatarProjectile_EndEffectsOnSceneEnd;
        table->enterState = EntityAvatarProjectileMumboBombo_EnterState;
        table->stepFlightBeforePhysics = EntityAvatarProjectileMumboBombo_StepBeforePhysics;
        table->stepIdle = entityAvatarProjectile_EndFlightEffects;
        table->stepFlight = entityAvatarProjectileGrenade_StepFlight;
    });
    return &objectClass;
}

// Rustbin

namespace
{
constexpr int32_t kActionMemoryClass = 41;
constexpr int32_t kStuckFilterInfo = 2;
constexpr int32_t kLooseFilterInfo = 12;
constexpr char kGravityDisabled[] = "Gravity Modifier (disabled)\n";
constexpr char kGravityActive[] = "Gravity Modifier (ACTIVE)\n";

void TellAttached(ProjectileRustbin* self)
{
    VehicleMessageRustBall message{};
    WorldMessage_Init(&message, kVehicleMsgRustBallAttached);
    message.ball = self;
    message.damageInterval = self->rustDamageInterval;
    message.damageRow = static_cast<float>(self->rustDamageRow);
    message.cue = self->rustCue;
    Send(self->stuckTo, &message);
}

void TellDetached(ProjectileRustbin* self)
{
    VehicleMessageEntity message{};
    WorldMessage_Init(&message, kVehicleMsgRustBallDetached);
    message.entity = self;
    Send(self->stuckTo, &message);
}

// Inlined: lets go of what it's stuck to.
void LetGo(ProjectileRustbin* self)
{
    if (self->stuckTo && self->stuckTo->type == kVehicleType)
        TellDetached(self);
    self->stuckTo = nullptr;
    self->constraint.isDone = 1;
}

void StopSound(ProjectileRustbin* self)
{
    if (AudioEmitter_IsPlaying(&self->stuckSound))
        AudioEmitter_Release(&self->stuckSound, true, 0);
}

void StopBeam(ProjectileRustbin* self)
{
    if (!self->beam)
        return;
    GravityGunBeam_Stop(self->beam);
    self->beam = nullptr;
}

void SetGravity(ProjectileRustbin* self, bool active)
{
    self->gravityModifier->isActive = active;
    self->gravityModifier->name = active ? kGravityActive : kGravityDisabled;
}

// Inlined: makes the gravity modifier and gives it to the world; one queued for removal only leaves that queue.
void AddGravity(ProjectileRustbin* self)
{
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(GravityModifierAction), kActionMemoryClass);
    auto* const action = new (memory) GravityModifierAction(self->rigidBody, -1.0f);
    action->memSizeAndFlags = sizeof(GravityModifierAction);
    self->gravityModifier = action;
    InlineArray& removals = self->world->physics.actionsToRemove;
    bool queued = false;
    for (void** it = InlineArray_Begin<void*>(removals); it < InlineArray_End<void*>(removals); ++it)
    {
        if (*it != action)
            continue;
        InlineArray_Remove(&removals, it);
        queued = true;
        break;
    }
    if (!queued)
        hkpWorld_AddAction(t_threadContext.world, action);
    SetGravity(self, false);
}

// What the owner's machine says it's stuck to.
Entity* NetTarget(const ProjectileRustbin* self)
{
    EntityAvatarProjectileNetObj* const net = Net(self);
    if (!net)
        return nullptr;
    NetObjKey key;
    NetField_ReadObjKey(&key, &FieldsOf(net)->attachedVehicleKey);
    if (!key.isValid)
        return nullptr;
    const MultiplayerObject* const other = PartyNetObjects_Find(net->party->netObjects, &key);
    return other ? reinterpret_cast<Entity*>(other->linkedObject) : nullptr;
}

// A vehicle it's stuck to broke up or merged: it lets go, and takes the one its constraint is on now.
void FollowVehicle(ProjectileRustbin* self, void* message)
{
    TellDetached(self);
    GruntbotConstraint_HandleMessage(&self->constraint, message);
    self->stuckTo = self->constraint.constraint || self->constraint.needsRemake ? self->constraint.target : nullptr;
    if (self->stuckTo)
        TellAttached(self);
}

float CastRadius(const Entity* entity)
{
    return entity->modelScale * entity->sphereRadius * entity->scaleZ;
}
} // namespace

// 0x82418238. The Xbox gives its own 3568 bytes.
void entityAvatarProjectileRustbin_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ProjectileRustbin);
    sizes->paramsSize = sizeof(ProjectileRustbinParams);
}

// 0x824183E8
int32_t entityAvatarProjectileRustbin_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = As<ProjectileRustbin>(object);
    const auto* const own = static_cast<const ProjectileRustbinParams*>(params);
    const auto* const world = reinterpret_cast<const GameWorld*>(Caff_Pointer(own->worldAddress));
    self->thresholdTime = own->thresholdTime;
    self->breakThreshold = own->breakThreshold;
    self->endBreakThreshold = own->endBreakThreshold;
    self->rustDamageInterval = own->rustDamageInterval;
    self->rustDamageRow = CollisionDamageTable_FindRow(&world->collisionEffects, own->rustDamageRowName);
    self->beam = nullptr;
    self->leavesTreeWhenIdle = 0;
    self->rustCue = own->rustCue;
    self->stuckCue = own->stuckCue;
    self->stickCue = own->stickCue;
    return 1;
}

// 0x82418478
void entityAvatarProjectileRustbin_Destroy(Object* object)
{
    StopBeam(As<ProjectileRustbin>(object));
}

// 0x82418350
void entityAvatarProjectileRustbin_Explode(ProjectileRustbin* self)
{
    const bool remote = IsRemote(self);
    Entity_RunCallouts(self, kCalloutHit, nullptr);
    if (!remote)
        entityAvatarProjectile_SetState(self, kProjectileStateExploding);
}

// 0x824184B8
void entityAvatarProjectileRustbin_HandleMessage(Object* object, void* message)
{
    auto* const self = As<ProjectileRustbin>(object);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgHitByActor:
    case kMsgRustBallShouldExplode:
        entityAvatarProjectileRustbin_Explode(self);
        break;
    case kObjMsgSceneAvatarRemoved:
        GruntbotConstraint_HandleMessage(&self->constraint, message);
        if (self->stuckTo && static_cast<const WorldMessageAvatarInserted*>(message)->object == self->stuckTo)
            self->stuckTo = nullptr;
        break;
    case kObjMsgSceneBegin:
        AddGravity(self);
        break;
    case kObjMsgSceneEnd:
        GruntbotConstraint_Destroy(&self->constraint);
        EndFlight(self);
        if (self->gravityModifier)
        {
            WorldPhysics_RemoveAction(&self->world->physics, self->gravityModifier);
            HavokReferencedObject_RemoveReference(self->gravityModifier);
            self->gravityModifier = nullptr;
        }
        break;
    case kObjMsgSceneRigidBodyRemoved:
        GruntbotConstraint_HandleMessage(&self->constraint, message);
        break;
    case kObjMsgBanjoSceneVehicleBreakUp:
    {
        const auto* const split = static_cast<const VehicleMessageBreakUp*>(message);
        if (self->stuckTo && (split->vehicle == self->stuckTo || split->newVehicle == self->stuckTo))
            FollowVehicle(self, message);
        break;
    }
    case kObjMsgBanjoSceneVehicleMerge:
    {
        const auto* const merge = static_cast<const VehicleMessageBreakUp*>(message);
        if (self->stuckTo && (merge->vehicle == self->stuckTo || merge->mergeTarget == self->stuckTo))
            FollowVehicle(self, message);
        break;
    }
    default:
        break;
    }
    entityAvatarProjectile_HandleMessage(object, message);
}

// 0x82418828
void entityAvatarProjectileRustbin_Step(Entity* entity, GameWorld* world)
{
    entityAvatarProjectile_Step(entity, world);
}

// 0x82418830
void entityAvatarProjectileRustbin_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    GruntbotConstraint_Step(&static_cast<ProjectileRustbin*>(entity)->constraint);
    entityAvatarProjectile_StepAfterPhysics(entity, world);
}

// 0x82418878. The torpedile's too.
void entityAvatarProjectileRustbin_EnterState(AvatarProjectile* self, int32_t state, int32_t old)
{
    if (state == kProjectileStateFlight)
        StartFlight(self);
    entityAvatarProjectile_EnterState(self, state, old);
}

// 0x824188E8
void entityAvatarProjectileRustbin_StepIdle(AvatarProjectile* projectile)
{
    EndFlight(projectile);
    LetGo(As<ProjectileRustbin>(projectile));
}

// 0x82418A30
void entityAvatarProjectileRustbin_StepLaunched(AvatarProjectile* projectile)
{
    StartFlight(projectile);
    As<ProjectileRustbin>(projectile)->isStuck = 0;
    entityAvatarProjectile_SetState(projectile, kProjectileStateFlight);
}

// 0x82418EF0. On the other machines it only stops where it runs into a vehicle.
void entityAvatarProjectileRustbin_StopAtVehicle(ProjectileRustbin* self)
{
    Query query(self->world);
    const int32_t count =
        query.Cast(self->position, AddScaled(self->position, self->velocity, self->frameTime), CastRadius(self));
    for (int32_t i = 0; i < count; ++i)
    {
        if (HitEntity(query.entry->results[i])->type != kVehicleType)
            continue;
        hkpRigidBody_setLinearVelocity(self->rigidBody, &kZero);
        hkpRigidBody_setAngularVelocity(self->rigidBody, &kZero);
    }
}

// 0x82418FF8. Sticks to a vehicle in this step's way; anything else there sets it off.
void entityAvatarProjectileRustbin_StickToHit(ProjectileRustbin* self)
{
    constexpr int32_t kSoundPoint = 4;
    GameWorld* const world = self->world;
    const Vec4 end = AddScaled(self->position, self->velocity, self->frameTime);
    Vec4 point = self->position;
    bool touched = false;
    bool skipped = false;
    Query query(world);
    query.Ignore(self);
    query.IgnoreList(self);
    const int32_t count = query.Cast(self->position, end, CastRadius(self));
    for (int32_t i = 0; i < count; ++i)
    {
        const CastHit& hit = query.First(i);
        if (!Takes(self, hit))
        {
            skipped = true;
            continue;
        }
        touched = true;
        self->stuckTo = HitEntity(query.entry->results[i]);
        point = hit.position;
        if (self->stuckTo->type != kVehicleType)
            continue;

        self->isStuck = 1;
        GruntbotConstraint_Attach(&self->constraint, self, nullptr, self->stuckTo, &point, 1, self->breakThreshold,
                                           self->endBreakThreshold, self->thresholdTime);
        entityAvatarProjectile_SendMoodReaction(self, self->stuckTo);
        TellAttached(self);
        self->holdsFlightTime = 1;
        EntityAvatarProjectileNetObj* const net = Net(self);
        if (net && NetObj_IsLocal(net) && self->stuckTo->netObject)
        {
            const NetObjKey key = self->stuckTo->netObject->key;
            NetField_WriteObjKey(&FieldsOf(net)->attachedVehicleKey, &key);
        }
        if (self->stickCue)
            World_PlayCue(world, &self->stickCue, &self->position, nullptr, 1.0f);
        if (self->stuckCue && !AudioEmitter_IsPlaying(&self->stuckSound))
            AudioEmitter_PlayCue(&world->audioWorkspace, &self->stuckSound, &self->stuckCue, self, kSoundPoint, nullptr, nullptr,
                                 1.0f);
        break;
    }
    if (touched)
    {
        EndFlight(self);
        if (!self->isStuck)
        {
            self->stuckTo = nullptr;
            Entity_RunHitCallouts(self, &point, &kUp);
            entityAvatarProjectile_SetState(self, kProjectileStateExploding);
        }
    }
    else if (skipped)
    {
        PullBack(self, end);
    }
}

// 0x82418AA0
void entityAvatarProjectileRustbin_StepFlight(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileRustbin>(projectile);
    const bool remote = IsRemote(self);
    EndAsOwner(self);
    Entity* const target = NetTarget(self);
    if (self->beam && target)
    {
        self->beam->hasFixedEnd = 1;
        self->beam->fixedEnd = target->position;
    }
    if (self->isStuck)
    {
        if (remote)
            return;
        SetGravity(self, false);
        HavokEntity_SetFilterInfo(self->rigidBody, kStuckFilterInfo);
        const bool holds = GruntbotConstraint_IsHolding(&self->constraint) || self->constraint.needsRemake;
        if (!self->stuckTo || !holds)
            entityAvatarProjectile_SetState(self, kProjectileStateExploding);
        return;
    }

    if (!remote)
    {
        SetGravity(self, true);
        HavokEntity_SetFilterInfo(self->rigidBody, kLooseFilterInfo);
    }
    else if (target)
    {
        self->isStuck = 1;
        self->stuckTo = target;
        const Vec4 position = target->position;
        self->beam = new GravityGunBeam(self->world, self, self, 1, 0, 1, false, &position, true);
        TellAttached(self);
    }
    const Vec4 position = self->position;
    if (remote)
        entityAvatarProjectileRustbin_StopAtVehicle(self);
    else
        entityAvatarProjectileRustbin_StickToHit(self);
    entityAvatarProjectile_UpdateWaterEntry(self);
    self->previousPosition = position;
    CalloutEffects_MoveToEntity(self, &self->flightEffects);
    if (self->ownerHit)
        EndFlight(self);
}

// 0x82418E20
void entityAvatarProjectileRustbin_StepExploding(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileRustbin>(projectile);
    StopSound(self);
    EndFlight(self);
    StopBeam(self);
    LetGo(self);
    entityAvatarProjectile_SetState(self, kProjectileStateOver);
}

// 0x82418970
void entityAvatarProjectileRustbin_StepTimedOut(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileRustbin>(projectile);
    StopSound(self);
    StopBeam(self);
    EndFlight(self);
    LetGo(self);
    entityAvatarProjectile_StepTimedOut(self);
}

// 0x82418298
void entityAvatarProjectileRustbin_InitClass(AvatarProjectileClass* objectClass)
{
    entityAvatarProjectile_InitClass(objectClass);
    objectClass->getSize = entityAvatarProjectileRustbin_GetSize;
    objectClass->init = entityAvatarProjectileRustbin_Init;
    objectClass->destroy = entityAvatarProjectileRustbin_Destroy;
    objectClass->handleMessage = entityAvatarProjectileRustbin_HandleMessage;
    objectClass->step = entityAvatarProjectileRustbin_Step;
    objectClass->stepAfterPhysics = entityAvatarProjectileRustbin_StepAfterPhysics;
    objectClass->enterState = entityAvatarProjectileRustbin_EnterState;
    objectClass->stepIdle = entityAvatarProjectileRustbin_StepIdle;
    objectClass->stepLaunched = entityAvatarProjectileRustbin_StepLaunched;
    objectClass->stepFlight = entityAvatarProjectileRustbin_StepFlight;
    objectClass->stepExploding = entityAvatarProjectileRustbin_StepExploding;
    objectClass->stepTimedOut = entityAvatarProjectileRustbin_StepTimedOut;
}

// 0x82418250
const AvatarProjectileClass* EntityAvatarProjectileRustbin_GetClass()
{
    static const AvatarProjectileClass objectClass = MakeTable(entityAvatarProjectileRustbin_InitClass);
    return &objectClass;
}

// Torpedile

// 0x82419540
int32_t entityAvatarProjectileTorpedile_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = As<ProjectileTorpedile>(object);
    const auto* const own = static_cast<const ProjectileTorpedileParams*>(params);
    self->turnRate = own->turnRate * kDegree;
    self->seekRange = own->seekRange;
    self->seekDelay = 0.0099999998f;
    return 1;
}

// 0x82419578. It's over once its target is gone.
void entityAvatarProjectileTorpedile_HandleMessage(Object* object, void* message)
{
    auto* const self = As<ProjectileTorpedile>(object);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneEnd)
    {
        EndFlight(self);
    }
    else if (type == kObjMsgSceneTargetRemoved &&
             static_cast<const WorldMessageTargetRemoved*>(message)->target == self->target)
    {
        self->target = nullptr;
        entityAvatarProjectile_SetState(self, kProjectileStateTimedOut);
    }
    entityAvatarProjectile_HandleMessage(object, message);
}

// 0x82419F10. Looks for a target ahead.
void entityAvatarProjectileTorpedile_SeekTarget(ProjectileTorpedile* self)
{
    constexpr float kAngle = 0.78539819f; // flt_82DA32F4
    const Vec4 position = self->position;
    const Vec4 forward = Forward(self);
    float found = 0.0f;
    self->target = TargetSearch_FindNearestToDirection(self, &position, &forward, self->seekRange * 0.5f, kAngle, &found,
                                                        self->targetKinds, self->targetSearchFlags, self->shooterKind);
}

// 0x82419C40. Turns toward its target, if it has one, and flies on.
void entityAvatarProjectileTorpedile_SteerAndMove(ProjectileTorpedile* self)
{
    const Vec4 position = self->position;
    if (self->target)
    {
        TurnToward(self, Direction(Subtract(TargetMiddle(self), position)), self->turnRate, 10.0f);
        self->flightVelocity = Scale(Forward(self), Length(self->flightVelocity));
    }
    KeepLast(self, position);
    SetPosition(self, AddScaled(position, self->flightVelocity, self->frameTime));
}

// 0x82419600. While turnRate is set it looks for a target every quarter of a second until it has one.
void entityAvatarProjectileTorpedile_StepBeforePhysics(AvatarProjectile* projectile)
{
    constexpr float kLookTime = 0.25f;
    auto* const self = As<ProjectileTorpedile>(projectile);
    const bool remote = IsRemote(self);
    if (self->turnRate == 0.0f)
    {
        const float time = self->frameTime;
        float angles[3];
        Entity_GetWorldAngles(self, angles);
        angles[0] = WrapNearest(time * 12.566371f + angles[0]);
        angles[1] = 0.0f;
        angles[2] = WrapNearest(time * kTwoPi);
        Entity_SetAngles(self, angles, 0);
        self->target = nullptr;
    }
    else if (!self->target && !remote && self->seekDelay != 0.0f)
    {
        self->seekDelay = std::max(self->seekDelay - self->frameTime, 0.0f);
        if (self->seekDelay == 0.0f)
        {
            entityAvatarProjectileTorpedile_SeekTarget(self);
            self->seekDelay = kLookTime;
        }
    }
    if (!remote)
        entityAvatarProjectileTorpedile_SteerAndMove(self);
    if (self->ownerTimedOut)
        entityAvatarProjectile_SetState(self, kProjectileStateTimedOut);
    CalloutEffects_MoveToEntity(self, &self->flightEffects);
}

// 0x82419928
void entityAvatarProjectileTorpedile_StepLaunched(AvatarProjectile* self)
{
    StartFlight(self);
    entityAvatarProjectile_SetState(self, kProjectileStateFlight);
}

// 0x82419990
void entityAvatarProjectileTorpedile_StopAtHit(ProjectileTorpedile* self)
{
    StopAtHit(self, 0.40000001f);
}

// 0x824197A8
void entityAvatarProjectileTorpedile_StepFlight(AvatarProjectile* self)
{
    if (!IsRemote(self))
        entityAvatarProjectileTorpedile_StopAtHit(As<ProjectileTorpedile>(self));
    else if (self->ownerHit)
        MoveToOwnersHit(self);
    entityAvatarProjectile_UpdateWaterEntry(self);
}

// 0x82419498
void entityAvatarProjectileTorpedile_InitClass(AvatarProjectileClass* objectClass)
{
    entityAvatarProjectile_InitClass(objectClass);
    objectClass->getSize = SizesOf<ProjectileTorpedile, ProjectileTorpedileParams>;
    objectClass->init = entityAvatarProjectileTorpedile_Init;
    objectClass->destroy = ObjectClass_DoNothing;
    objectClass->handleMessage = entityAvatarProjectileTorpedile_HandleMessage;
    objectClass->enterState = entityAvatarProjectileRustbin_EnterState;
    objectClass->stepFlightBeforePhysics = entityAvatarProjectileTorpedile_StepBeforePhysics;
    objectClass->stepIdle = entityAvatarProjectile_EndFlightEffects;
    objectClass->stepLaunched = entityAvatarProjectileTorpedile_StepLaunched;
    objectClass->stepFlight = entityAvatarProjectileTorpedile_StepFlight;
}

// 0x82419450
const AvatarProjectileClass* EntityAvatarProjectileTorpedile_GetClass()
{
    static const AvatarProjectileClass objectClass = MakeTable(entityAvatarProjectileTorpedile_InitClass);
    return &objectClass;
}

// WeldarsBreath

namespace
{
// Inlined: a scorch mark at the hit, turned at random about the way the breath came.
void AddScorchMark(ProjectileWeldarsBreath* self, const Vec4& point)
{
    constexpr uint32_t kDecalType = 2;
    GameWorld* const world = self->world;
    const float time = world->clock.time;
    VolumetricDecalSet* decals = world->decalEntries;
    while (decals && decals->type != kDecalType)
        decals = decals->next;
    if (!decals)
        decals = VolumetricDecals_CreateSet(world, &g_scorchDecalVertexShaderId, &g_scorchDecalPixelShaderId, &g_scorchMarkTextureId, nullptr,
                                               kDecalType);

    const Vec4 way = Subtract(self->launchPosition, point);
    const Vec4 side = Vec3_Cross(way, RandomDirection());
    Matrix44 matrix{};
    matrix.r[0] = Direction(side);
    matrix.r[1] = Direction(way);
    matrix.r[2] = Direction(Vec3_Cross(side, way));
    const float size = Random() * 2.75f + 0.75f;
    const float x = Random() + point.x - 0.5f;
    const float y = Random() + point.y - 0.5f;
    const float z = Random() + point.z - 0.5f;
    matrix.r[3] = Vec4{x, y, z, 1.0f};
    const float life = Random() * 3.0f + 4.0f;
    VolumetricDecalSet_AddDecal(decals, &matrix.r[0].x, size, 2.5f, size, 0.80000001f, time, life, 0.1f, 0.0f, 0);
}
} // namespace

// 0x8241A018. The Xbox gives its own 3424 bytes.
void entityAvatarProjectileWeldarsBreath_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ProjectileWeldarsBreath);
    sizes->paramsSize = sizeof(ProjectileWeldarsBreathParams);
}

// 0x8241A120
int32_t entityAvatarProjectileWeldarsBreath_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = As<ProjectileWeldarsBreath>(object);
    const auto* const own = static_cast<const ProjectileWeldarsBreathParams*>(params);
    self->startRadius = own->startRadius;
    self->endRadius = own->endRadius;
    self->burnTime = own->burnTime;
    self->explosionGrowth = own->explosionGrowth;
    return 1;
}

// 0x8241A150. Its block keeps the flames, which its next breath adds to.
void entityAvatarProjectileWeldarsBreath_StepLaunched(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileWeldarsBreath>(projectile);
    self->currentRadius = self->startRadius;
    Entity* const shooter = self->firedFrom;
    VehicleBlock* const block = self->firingBlock;
    entityAvatarProjectile_SetState(self, kProjectileStateFlight);
    if (!block)
        return;
    if (!block->flames)
        block->flames = new FlameParticlesEffect(block->vehicle->world);
    if (!shooter)
        return;
    if (block->flames)
        block->flames->SetEmission(self->position, self->flightVelocity, shooter->velocity, self->startRadius, self->endRadius, self->flightTime,
                                   0.40000001f);
    SendFire(shooter, self->burnTime);
}

// 0x8241A7C0
void entityAvatarProjectileWeldarsBreath_MoveAndWiden(ProjectileWeldarsBreath* self)
{
    const float time = self->frameTime;
    const Vec4 position = self->position;
    self->previousPosition = position;
    SetPosition(self, AddScaled(position, self->flightVelocity, time));
    self->currentRadius += (self->endRadius - self->startRadius) / self->flightTime * time;
}

// 0x8241A240
void entityAvatarProjectileWeldarsBreath_StepBeforePhysics(AvatarProjectile* projectile)
{
    entityAvatarProjectileWeldarsBreath_MoveAndWiden(As<ProjectileWeldarsBreath>(projectile));
}

// 0x8241A250. Burns all it reached since the last step but its own kind, half the time with a scorch mark.
void entityAvatarProjectileWeldarsBreath_BurnHits(ProjectileWeldarsBreath* self)
{
    bool hit = false;
    {
        Query query(self->world);
        query.IgnoreList(self);
        const int32_t count = query.Cast(self->previousPosition, self->position, self->currentRadius);
        for (int32_t i = 0; i < count; ++i)
        {
            Entity* const entity = HitEntity(query.entry->results[i]);
            if (entity->type == self->type)
                continue;
            const CastHit& first = query.First(i);
            entityAvatarProjectile_SendMoodReaction(self, entity);
            if (!hit)
            {
                Entity_RunHitCallouts(self, &first.position, &first.normal);
                if (Random() <= 0.5f)
                    AddScorchMark(self, first.position);
            }
            SendFire(entity, self->burnTime);
            hit = true;
        }
    }
    if (!hit)
        return;
    self->explosion.startRadius = self->currentRadius;
    self->explosion.endRadius = self->explosionGrowth + self->currentRadius;
    if (self->firedFrom)
        IgnoredEntities_Add(&self->explosion.reachedEntities, self->world, self->firedFrom, 1);
    self->hitPosition = self->position;
    entityAvatarProjectile_SetState(self, kProjectileStateExploding);
}

// 0x8241A248
void entityAvatarProjectileWeldarsBreath_StepFlight(AvatarProjectile* projectile)
{
    entityAvatarProjectileWeldarsBreath_BurnHits(As<ProjectileWeldarsBreath>(projectile));
}

// 0x8241A078
void entityAvatarProjectileWeldarsBreath_InitClass(AvatarProjectileClass* objectClass)
{
    entityAvatarProjectile_InitClass(objectClass);
    objectClass->getSize = entityAvatarProjectileWeldarsBreath_GetSize;
    objectClass->init = entityAvatarProjectileWeldarsBreath_Init;
    objectClass->destroy = ObjectClass_DoNothing;
    objectClass->handleMessage = entityAvatarProjectile_ForwardMessage;
    objectClass->step = entityAvatarProjectile_Step;
    objectClass->stepAfterPhysics = entityAvatarProjectile_StepAfterPhysics;
    objectClass->stepFlightBeforePhysics = entityAvatarProjectileWeldarsBreath_StepBeforePhysics;
    objectClass->stepLaunched = entityAvatarProjectileWeldarsBreath_StepLaunched;
    objectClass->stepFlight = entityAvatarProjectileWeldarsBreath_StepFlight;
}

// 0x8241A030
const AvatarProjectileClass* EntityAvatarProjectileWeldarsBreath_GetClass()
{
    static const AvatarProjectileClass objectClass = MakeTable(entityAvatarProjectileWeldarsBreath_InitClass);
    return &objectClass;
}
