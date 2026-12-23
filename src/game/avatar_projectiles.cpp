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
constexpr int32_t kCalloutPhase1 = 245; // ClockworkKazooie's
constexpr int32_t kCalloutPhase3 = 247; // likewise, as it dives and as it's over
constexpr float kPi = 3.1415927f;
constexpr float kTwoPi = 6.2831855f;
constexpr float kDegree = 0.017453292f;
constexpr Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kUp{0.0f, 1.0f, 0.0f, 0.0f};

constexpr uint32_t kRecordOngoing = 1;            // a CollisionContactRecord's flags: not a new contact
constexpr uint32_t kRecordFlag4 = 4;
constexpr uint32_t kRecordFlag800000 = 0x800000;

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
        Common_util_8229C850(self->callouts, kCalloutFlight, Group822755D0_823A8098, nullptr, self, &self->flightEffects);
}

void EndFlight(AvatarProjectile* self)
{
    Common_util_821B6020(self, &self->flightEffects);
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
        entityAvatarProjectile_SetState(self, kProjectileState4);
    }
    else if (self->ownerHit)
    {
        Common_util_821D23E0(self, &self->ownerHitPosition, nullptr, 0, 0);
        self->hitPosition = self->ownerHitPosition;
        Common_util_823A5608(self, &self->ownerHitPosition, &kUp);
        entityAvatarProjectile_SetState(self, kProjectileState3);
    }
}
// The hit half of that for the ones that set their position themselves.
void MoveToOwnersHit(AvatarProjectile* self)
{
    SetPosition(self, self->ownerHitPosition);
    self->hitPosition = self->ownerHitPosition;
    Common_util_823A5608(self, &self->ownerHitPosition, &kUp);
    EndFlight(self);
    entityAvatarProjectile_SetState(self, kProjectileState3);
}

// Whether a contact of its own body counts, as Takes has it for a query's hit.
bool TakesContact(const AvatarProjectile* self, const CollisionContact& contact)
{
    if (contact.otherPart && self->firingBlock &&
        reinterpret_cast<const VehicleBlock*>(Caff_Pointer(contact.otherPart)) == self->firingBlock)
        return false;
    const auto* const entity = static_cast<const Entity*>(contact.otherEntity);
    return !entity || Common_util_823AC618(self, entity, contact.point);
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
    return model ? Common_util_82235610(&model->effects, name) : nullptr;
}

void SendFire(Entity* entity, float time)
{
    VehicleMessageFloat message{};
    WorldMessage_Init(&message, kVehicleMsgHitByFire);
    message.unk04 = time;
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
    Common_util_82217FD0(self, current);
    float pitch;
    float yaw;
    Vector3_ToPitchYaw(&pitch, &yaw, way);
    const float angles[3] = {Common_util_82210520(current[0], pitch, 0.0f, maxStep, gain, self->frameTime),
                             Common_util_82210520(current[1], yaw, 0.0f, maxStep, gain, self->frameTime), 0.0f};
    Common_util_82224670(self, angles, 0);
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
            Common_util_823A5608(self, &first.position, &first.normal);
            point = first.position;
            NoteVehicle(self, entity);
            Common_util_824112C8(self, entity);
            hit = true;
        }
    }
    if (hit)
    {
        EndFlight(self);
        self->hitPosition = point;
        if (Dot3(self->flightVelocity, self->flightVelocity) > kLeastSpeedSq)
            self->hitPosition = AddScaled(point, Direction(self->flightVelocity), kBackOff);
        entityAvatarProjectile_SetState(self, kProjectileState3);
    }
    else if (skipped)
    {
        PullBack(self, position);
    }
}
} // namespace

// Shared by several classes.

// 0x82414218
void j_entityAvatarProjectile_HandleMessage(Object* object, void* message)
{
    entityAvatarProjectile_HandleMessage(object, message);
}

// 0x82415530
void MultiRef_callback_82415530(Object* object, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type == kObjMsgSceneEnd)
        EndFlight(As<AvatarProjectile>(object));
    entityAvatarProjectile_HandleMessage(object, message);
}

// 0x824165F0
void MultiRef_callback_824165F0(AvatarProjectile* self)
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
void entityAvatarProjectileCitrusSlick_Slot15_helper(ProjectileCitrusSlick* self)
{
    ForContacts(self, [self](const CollisionContact& contact, uint32_t flags) {
        auto* const entity = static_cast<Entity*>(contact.otherEntity);
        if (self->hasReducedGrip || (flags & kRecordOngoing) || !TakesContact(self, contact) || !entity)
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
                Common_util_823A5580(self, kCalloutHit, &contact.point);
                Common_util_824112C8(self, entity);
            }
            self->hasReducedGrip = 1;
        }
        return false;
    });
}

// 0x82411ED0
void entityAvatarProjectileCitrusSlick_Slot15(AvatarProjectile* projectile)
{
    const Vec4 position = projectile->position;
    entityAvatarProjectileCitrusSlick_Slot15_helper(As<ProjectileCitrusSlick>(projectile));
    projectile->previousPosition = position;
}

// 0x82411F28
void entityAvatarProjectileCitrusSlick_Slot18(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileCitrusSlick>(projectile);
    if (!self->hasReducedGrip)
        return;
    entityAvatarProjectile_SetState(self, kProjectileState5);
    self->hasReducedGrip = 0;
}

// 0x82411F70
void entityAvatarProjectileCitrusSlick_Slot20(AvatarProjectile* self)
{
    Common_util_82223698(self, kCalloutTimeOut, nullptr);
    EndFlight(self);
    entityAvatarProjectile_SetState(self, kProjectileState5);
}

// 0x82411DF8
void entityAvatarProjectileCitrusSlick_InitClass(AvatarProjectileClass* objectClass)
{
    entityAvatarProjectile_InitClass(objectClass);
    objectClass->getSize = entityAvatarProjectileCitrusSlick_GetSize;
    objectClass->init = entityAvatarProjectileCitrusSlick_Init;
    objectClass->destroy = ObjectClass_DoNothing;
    objectClass->handleMessage = j_entityAvatarProjectile_HandleMessage;
    objectClass->step = entityAvatarProjectile_Slot5;
    objectClass->stepAfterPhysics = entityAvatarProjectile_Slot6;
    objectClass->stepFlightBeforePhysics = entityAvatarProjectileCitrusSlick_Slot15;
    objectClass->stepFlight = entityAvatarProjectileCitrusSlick_Slot18;
    objectClass->stepTimedOut = entityAvatarProjectileCitrusSlick_Slot20;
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
        if (self->state != kProjectileState3)
            entityAvatarProjectile_SetState(self, kProjectileState3);
    }
    entityAvatarProjectile_HandleMessage(object, message);
}

// 0x824136A0. The velocity that meets its target at speed diveSpeed; false, with it left alone, when none does.
bool EntityAvatarProjectileClockworkKazooie_GetClass_callback_helper_824136A0(ProjectileClockworkKazooie* self)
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
void EntityAvatarProjectileClockworkKazooie_GetClass_callback_helper_82412AA8(ProjectileClockworkKazooie* self)
{
    constexpr float kGravity = 19.6f;
    const float time = self->frameTime;
    const bool remote = IsRemote(self);
    if (!remote && !self->target)
    {
        entityAvatarProjectile_SetState(self, kProjectileState3);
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
        Common_util_82223698(self, kCalloutPhase1, nullptr);
    }
}

// 0x82412D00. Phase 1: circling its way to above the target, slower the further it's turned off it.
void EntityAvatarProjectileClockworkKazooie_GetClass_callback_helper_82412D00(ProjectileClockworkKazooie* self)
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
        entityAvatarProjectile_SetState(self, kProjectileState3);
        return;
    }
    const Vec4 position = self->position;
    Vec4 target = TargetMiddle(self);
    target.y += kAbove;
    self->circleAngle = WrapPositive(time * kCircleSpeed + self->circleAngle);
    Vec4 yAxis;
    Common_util_82257258(self, &yAxis);
    Vec4 xAxis;
    Common_util_822BA6C0(self, &xAxis);
    const float s = Math_Sin_8221C130(self->circleAngle) * kCircleSize;
    const float c = Math_Cos_8221C298(self->circleAngle) * kCircleSize;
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
void EntityAvatarProjectileClockworkKazooie_GetClass_callback_helper_824131D8(ProjectileClockworkKazooie* self)
{
    constexpr float kLeastSq = 0.000099999997f;
    constexpr float kLeastStep = 0.0099999998f;
    const float time = self->frameTime;
    if (IsRemote(self))
        return;
    if (!self->target)
    {
        entityAvatarProjectile_SetState(self, kProjectileState3);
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
        EntityAvatarProjectileClockworkKazooie_GetClass_callback_helper_824136A0(self);
        self->phase = 3;
        Common_util_82223698(self, kCalloutPhase3, nullptr);
        Common_util_82223698(self, kCalloutDive, nullptr);
    }
}

// 0x824134E8. Phase 3: straight on.
void EntityAvatarProjectileClockworkKazooie_GetClass_callback_helper_824134E8(ProjectileClockworkKazooie* self)
{
    if (IsRemote(self))
        return;
    if (!self->target)
    {
        entityAvatarProjectile_SetState(self, kProjectileState3);
        return;
    }
    const Vec4 position = self->position;
    TurnToward(self, self->flightVelocity, kTwoPi, 10.0f);
    self->previousPosition = position;
    SetPosition(self, AddScaled(position, self->flightVelocity, self->frameTime));
}

// 0x82412808
void EntityAvatarProjectileClockworkKazooie_GetClass_callback_helper(ProjectileClockworkKazooie* self)
{
    StopAtHit(self, 1.0f);
}

// 0x82412680. Without a target it goes off at once.
void EntityAvatarProjectileClockworkKazooie_Slot17(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileClockworkKazooie>(projectile);
    if (!IsRemote(self) && !self->target)
    {
        entityAvatarProjectile_SetState(self, kProjectileState3);
        return;
    }
    self->phase = 0;
    self->phaseTime = 0.0f;
    Common_util_821C5848(self, Common_util_8229BE40(self, "fly", nullptr));
    float angles[3];
    Common_util_82217FD0(self, angles);
    self->flightVelocity = Scale(Common_util_82234CA8(angles, kUp), self->flightSpeed);
    StartFlight(self);
    entityAvatarProjectile_SetState(self, kProjectileState2);
}

// 0x82412408
void EntityAvatarProjectileClockworkKazooie_Slot18(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileClockworkKazooie>(projectile);
    const bool remote = IsRemote(self);
    switch (self->phase)
    {
    case 0:
        EntityAvatarProjectileClockworkKazooie_GetClass_callback_helper_82412AA8(self);
        break;
    case 1:
        EntityAvatarProjectileClockworkKazooie_GetClass_callback_helper_82412D00(self);
        break;
    case 2:
        EntityAvatarProjectileClockworkKazooie_GetClass_callback_helper_824131D8(self);
        break;
    case 3:
        EntityAvatarProjectileClockworkKazooie_GetClass_callback_helper_824134E8(self);
        break;
    default:
        break;
    }
    if (!remote)
        EntityAvatarProjectileClockworkKazooie_GetClass_callback_helper(self);
    else if (EntityAvatarProjectileNetObj* const net = Net(self))
        self->phase = FieldsOf(net)->subState.vf14();
    entityAvatarProjectile_UpdateWaterEntry(self);
    Common_util_823A7DB0(self, &self->flightEffects);
    if (!remote)
    {
        EntityAvatarProjectileNetObj* const net = Net(self);
        if (net && NetObj_IsLocal(net))
            AvatarNetObj_util_8268F8C8(&FieldsOf(net)->subState, self->phase);
    }
    if (self->ownerTimedOut)
        entityAvatarProjectile_SetState(self, kProjectileState4);
    else if (self->ownerHit)
        MoveToOwnersHit(self);
}

// 0x824127B8
void EntityAvatarProjectileClockworkKazooie_Slot14(AvatarProjectile* self, int32_t old, int32_t state)
{
    if (old == kProjectileState2 && state != kProjectileState2)
        Common_util_82223698(self, kCalloutPhase3, nullptr);
    entityAvatarProjectile_Slot14(self, old, state);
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
        table->leaveState = EntityAvatarProjectileClockworkKazooie_Slot14;
        table->stepIdle = MultiRef_callback_824165F0;
        table->stepLaunched = EntityAvatarProjectileClockworkKazooie_Slot17;
        table->stepFlight = EntityAvatarProjectileClockworkKazooie_Slot18;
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
void entityAvatarProjectileEgg_Slot13(AvatarProjectile* projectile, int32_t state, int32_t old)
{
    constexpr float kLeastSpin = 50.265484f;
    constexpr float kSpinRange = 25.13274f;
    auto* const self = As<ProjectileEgg>(projectile);
    if (state == kProjectileState2)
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
    entityAvatarProjectile_Slot13(self, state, old);
}

// 0x82414030
void entityAvatarProjectileEgg_Slot23(AvatarProjectile* self, Entity* entity, const CastHit* hit,
                                      const Array*, int32_t)
{
    const Vec4 velocity = self->velocity;
    Common_util_823A5608(self, &hit->position, &hit->normal);
    void* body = nullptr;
    Common_util_823AC578(self, entity, &velocity, self->damageScale, hit, self->contactFlags, &body);
    if (!g_isOnline)
        Common_util_82542860(body ? body : hit->body, &hit->position, &velocity, self->damage, kXboxFrameTime);
    Common_util_824112C8(self, entity);
    EndFlight(self);
}

// 0x82413E30. What it hit since the last step.
void entityAvatarProjectileEgg_InitClass_callback_helper(ProjectileEgg* self)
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
                entityAvatarProjectileEgg_Slot23(self, HitEntity(query.entry->results[i]), &hit, nullptr, 1);
                entityAvatarProjectile_SetState(self, kProjectileState5);
                break;
            }
            skipped = true;
        }
    }
    if (skipped)
        PullBack(self, position);
}

// 0x82413C20
void entityAvatarProjectileEgg_Slot18(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileEgg>(projectile);
    float s;
    float c;
    Math_SinCos((self->world->clock.time - self->launchTime) * self->spin.w * 0.5f, &s, &c);
    const Vec4 spin{self->spin.x * s, self->spin.y * s, self->spin.z * s, c};
    self->rotation = Quat_Normalize(Quat_Multiply(self->startRotation, spin));
    self->wantedRotation = self->rotation;
    self->hasTransform = 0;
    Common_util_82217AC8(self);

    const Vec4 position = self->position;
    SetPosition(self, AddScaled(position, self->velocity, self->frameTime));
    KeepLast(self, position);
    entityAvatarProjectileEgg_InitClass_callback_helper(self);
    Common_util_823A7DB0(self, &self->flightEffects);
}

// 0x82413860
void entityAvatarProjectileEgg_InitClass(AvatarProjectileClass* objectClass)
{
    entityAvatarProjectile_InitClass(objectClass);
    objectClass->getSize = entityAvatarProjectileEgg_GetSize;
    objectClass->init = entityAvatarProjectileEgg_Init;
    objectClass->destroy = ObjectClass_DoNothing;
    objectClass->handleMessage = MultiRef_callback_82415530;
    objectClass->step = entityAvatarProjectile_Slot5;
    objectClass->stepAfterPhysics = entityAvatarProjectile_Slot6;
    objectClass->enterState = entityAvatarProjectileEgg_Slot13;
    objectClass->stepIdle = MultiRef_callback_824165F0;
    objectClass->stepLaunched = entityAvatarProjectile_Slot17;
    objectClass->stepFlight = entityAvatarProjectileEgg_Slot18;
    objectClass->hitEntity = entityAvatarProjectileEgg_Slot23;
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
void entityAvatarProjectileEmp_Slot17_callback(Entity* entity, Entity* owner)
{
    auto* const self = static_cast<ProjectileEmp*>(owner);
    EmpMessage message{};
    WorldMessage_Init(&message, kVehicleMsgHitByEMP);
    message.duration = self->empDuration;
    message.projectile = self;
    message.unk0C = 0;
    Send(entity, &message);
    Common_util_824112C8(self, entity);
}

// 0x82414220
void entityAvatarProjectileEmp_Slot17(AvatarProjectile* self)
{
    constexpr uint32_t kExplosionFlags = 0x100080;
    self->explosion.reachOverride = entityAvatarProjectileEmp_Slot17_callback;
    self->explosion.queryFlags = kExplosionFlags;
    self->explosion.contactFlags &= ~0x10u;
    entityAvatarProjectile_SetState(self, kProjectileState2);
}

// 0x82414260
void entityAvatarProjectileEmp_Slot18(AvatarProjectile* projectile)
{
    constexpr int32_t kParam7 = 7;
    constexpr int32_t kParam10 = 10;
    auto* const self = As<ProjectileEmp>(projectile);
    self->hitPosition = self->position;
    Common_util_82223698(self, kCalloutHit, nullptr);
    if (EffectInstance* const pulse = FiringEffect(self, "empPulse"))
    {
        const float time = self->explosion.duration;
        pulse->vf1(kParam10, std::bit_cast<uint32_t>(self->explosion.endRadius));
        pulse->vf1(kParam7, std::bit_cast<uint32_t>(time));
    }
    if (self->cue)
        World_PlayCue(self->world, &self->cue, &self->position, nullptr, 1.0f);
    entityAvatarProjectile_SetState(self, kProjectileState3);
}

// 0x82414380
void entityAvatarProjectileEmp_Slot19(AvatarProjectile* self)
{
    if (!self->explosion.isRunning || Common_util_82542750(&self->explosion))
        entityAvatarProjectile_SetState(self, kProjectileState5);
}

// 0x82414150
void entityAvatarProjectileEmp_InitClass(AvatarProjectileClass* objectClass)
{
    entityAvatarProjectile_InitClass(objectClass);
    objectClass->getSize = entityAvatarProjectileEmp_GetSize;
    objectClass->init = entityAvatarProjectileEmp_Init;
    objectClass->destroy = ObjectClass_DoNothing;
    objectClass->handleMessage = j_entityAvatarProjectile_HandleMessage;
    objectClass->stepLaunched = entityAvatarProjectileEmp_Slot17;
    objectClass->stepFlight = entityAvatarProjectileEmp_Slot18;
    objectClass->stepExploding = entityAvatarProjectileEmp_Slot19;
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
        Common_util_821DA768(self->trailEffect);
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
            Common_util_821DA768(self->trailEffect);
    }
    else if (type == kObjMsgSceneEnd && self->trailEffect)
    {
        Common_util_821ED860(self->world->effectManager, self->trailEffect);
        self->trailEffect = nullptr;
    }
    entityAvatarProjectile_HandleMessage(object, message);
}

// 0x82414710
void entityAvatarProjectileFreezeezy_Slot13(AvatarProjectile* projectile, int32_t state, int32_t old)
{
    auto* const self = As<ProjectileFreezeezy>(projectile);
    if (state == kProjectileState2 && !self->trailEffect)
        self->trailEffect = SpawnTrail(self);
    entityAvatarProjectile_Slot13(self, state, old);
}

// 0x82414A98
void entityAvatarProjectileFreezeezy_Slot16(AvatarProjectile* projectile)
{
    StopTrail(As<ProjectileFreezeezy>(projectile));
}

// 0x82414A38
void entityAvatarProjectileFreezeezy_Slot17(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileFreezeezy>(projectile);
    if (Effect* const trail = self->trailEffect)
    {
        trail->placedPosition = self->position;
        Common_util_821DDB40(trail);
    }
    entityAvatarProjectile_SetState(self, kProjectileState2);
}

// 0x82414D38
void entityAvatarProjectileFreezeezy_Slot23(AvatarProjectile* projectile, Entity* entity,
                                            const CastHit* hit, const Array*, int32_t first)
{
    auto* const self = As<ProjectileFreezeezy>(projectile);
    if (!IsLocal(self))
        return;
    const Vec4 velocity = self->velocity;
    if (first)
        Common_util_823A5608(self, &hit->position, &hit->normal);
    Common_util_823AC578(self, entity, &velocity, self->damageScale, hit, self->contactFlags, nullptr);
    StopTrail(self);
    VehicleMessageFreeze message{};
    WorldMessage_Init(&message, kVehicleMsgFreeze);
    message.duration = self->freezeTime;
    message.refreezeDelay = self->refreezeDelay;
    message.block = reinterpret_cast<VehicleBlock*>(Caff_Pointer(hit->part));
    message.notifiesRemotes = 1;
    Send(entity, &message);
    Common_util_824112C8(self, entity);
}

// 0x82414B18. Everything it hit since the last step.
void entityAvatarProjectileFreezeezy_InitClass_callback_helper(ProjectileFreezeezy* self)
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
            entityAvatarProjectileFreezeezy_Slot23(self, HitEntity(query.entry->results[i]), &first, nullptr, !hit);
            hit = true;
        }
    }
    if (hit)
    {
        StopTrail(self);
        entityAvatarProjectile_SetState(self, kProjectileState3);
    }
    else if (skipped)
    {
        PullBack(self, position);
    }
}

// 0x82414838
void entityAvatarProjectileFreezeezy_Slot18(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileFreezeezy>(projectile);
    const bool remote = IsRemote(self);
    const Vec4 position = self->position;
    KeepLast(self, position);
    SetPosition(self, AddScaled(position, self->flightVelocity, self->frameTime));
    if (!remote)
        entityAvatarProjectileFreezeezy_InitClass_callback_helper(self);
    entityAvatarProjectile_UpdateWaterEntry(self);
    if (self->trailEffect)
        self->trailEffect->placedPosition = self->position;
    EndAsOwner(self);
}

// 0x82414AB8
void entityAvatarProjectileFreezeezy_Slot20(AvatarProjectile* projectile)
{
    StopTrail(As<ProjectileFreezeezy>(projectile));
    entityAvatarProjectile_Slot20(projectile);
}

// 0x824144B0
void entityAvatarProjectileFreezeezy_InitClass(AvatarProjectileClass* objectClass)
{
    entityAvatarProjectile_InitClass(objectClass);
    objectClass->getSize = entityAvatarProjectileFreezeezy_GetSize;
    objectClass->init = entityAvatarProjectileFreezeezy_Init;
    objectClass->destroy = ObjectClass_DoNothing;
    objectClass->handleMessage = entityAvatarProjectileFreezeezy_HandleMessage;
    objectClass->enterState = entityAvatarProjectileFreezeezy_Slot13;
    objectClass->stepIdle = entityAvatarProjectileFreezeezy_Slot16;
    objectClass->stepLaunched = entityAvatarProjectileFreezeezy_Slot17;
    objectClass->stepFlight = entityAvatarProjectileFreezeezy_Slot18;
    objectClass->stepTimedOut = entityAvatarProjectileFreezeezy_Slot20;
    objectClass->hitEntity = entityAvatarProjectileFreezeezy_Slot23;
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
void entityAvatarProjectile_SetState_wrapper_callback(Entity* entity, Entity* owner)
{
    Common_util_824112C8(static_cast<AvatarProjectile*>(owner), entity);
}

// 0x82415588
void entityAvatarProjectileGrenade_Slot17(AvatarProjectile* self)
{
    self->explosion.onReach = entityAvatarProjectile_SetState_wrapper_callback;
    entityAvatarProjectile_SetState(self, kProjectileState2);
}

// 0x824155A8. Launched, it tumbles at random.
void entityAvatarProjectileGrenade_Slot13(AvatarProjectile* projectile, int32_t state, int32_t old)
{
    constexpr float kSpin = 37.699112f;
    auto* const self = As<ProjectileGrenade>(projectile);
    if (state == kProjectileState2)
    {
        const float z = Random() * (kSpin * 2.0f) - kSpin;
        const float y = Random() * (kSpin * 2.0f) - kSpin;
        const float x = Random() * (kSpin * 2.0f) - kSpin;
        const Vec4 spin{x, y, z, 0.0f};
        hkpRigidBody_setAngularVelocity(self->rigidBody, &spin);
        self->bounceCount = 0;
        StartFlight(self);
    }
    else if (state == kProjectileState3)
    {
        EndFlight(self);
        Common_util_823A5608(self, &self->hitPosition, &kZero);
    }
    entityAvatarProjectile_Slot13(self, state, old);
}

// 0x824157E0. It goes off on something new, or as a contact brings its bounces, one a step at most, to maxBounces.
void entityAvatarProjectileGrenade_InitClass_callback_helper(ProjectileGrenade* self)
{
    bool counted = false;
    ForContacts(self, [self, &counted](const CollisionContact& contact, uint32_t flags) {
        if (flags & kRecordOngoing)
        {
            if ((flags & kRecordFlag4) || counted)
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
void entityAvatarProjectileGrenade_Slot15(AvatarProjectile* projectile)
{
    const Vec4 position = projectile->position;
    if (!IsRemote(projectile))
        entityAvatarProjectileGrenade_InitClass_callback_helper(As<ProjectileGrenade>(projectile));
    projectile->previousPosition = position;
}

// 0x82416600. The mumbo bombo's too.
void entityAvatarProjectileGrenade_Slot18(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileMumboBombo>(projectile);
    if (self->hasGoneOff)
    {
        self->hitPosition = self->position;
        entityAvatarProjectile_SetState(self, kProjectileState3);
        self->hasGoneOff = 0;
    }
    EndAsOwner(self);
    Common_util_823A7DB0(self, &self->flightEffects);
}

// 0x82415468
void entityAvatarProjectileGrenade_InitClass(AvatarProjectileClass* objectClass)
{
    entityAvatarProjectile_InitClass(objectClass);
    objectClass->getSize = entityAvatarProjectileGrenade_GetSize;
    objectClass->init = entityAvatarProjectileGrenade_Init;
    objectClass->destroy = ObjectClass_DoNothing;
    objectClass->handleMessage = MultiRef_callback_82415530;
    objectClass->enterState = entityAvatarProjectileGrenade_Slot13;
    objectClass->stepFlightBeforePhysics = entityAvatarProjectileGrenade_Slot15;
    objectClass->stepIdle = MultiRef_callback_824165F0;
    objectClass->stepLaunched = entityAvatarProjectileGrenade_Slot17;
    objectClass->stepFlight = entityAvatarProjectileGrenade_Slot18;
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
void InlineArray_Free_thunk_82415A58(Object* object)
{
    InlineArray_Free(&As<ProjectileGruntbotSpawner>(object)->objectAssets);
}

// 0x82415A60
void EntityAvatarProjectileGruntbotSpawner_Slot20(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileGruntbotSpawner>(projectile);
    const auto pick = static_cast<int32_t>(Random() * static_cast<float>(self->objectAssets.count));
    const AssetId* const id = InlineArray_Begin<const AssetId>(self->objectAssets) + pick;
    const Vec4 position = self->position;
    float angles[3];
    Common_util_82217FD0(self, angles);
    World_SpawnObjectFromAssetUnscaled(self->world, &position, angles, id, nullptr, nullptr, 0, 0, 0);
    entityAvatarProjectile_SetState(self, kProjectileState5);
}

// 0x82415940
const AvatarProjectileClass* EntityAvatarProjectileGruntbotSpawner_GetClass()
{
    static const AvatarProjectileClass objectClass = MakeTable([](AvatarProjectileClass* table) {
        entityAvatarProjectile_InitClass(table);
        table->getSize = EntityAvatarProjectileGruntbotSpawner_GetSize;
        table->init = EntityAvatarProjectileGruntbotSpawner_Init;
        table->destroy = InlineArray_Free_thunk_82415A58;
        table->handleMessage = j_entityAvatarProjectile_HandleMessage;
        table->stepTimedOut = EntityAvatarProjectileGruntbotSpawner_Slot20;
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
void EntityAvatarProjectileLaser_Slot17(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileLaser>(projectile);
    if (self->firedFrom)
        SendFire(self->firedFrom, self->burnTime);
    entityAvatarProjectile_SetState(self, kProjectileState2);
}

// 0x82415E28. Burns everything along the way, the last result first.
void UsesStr_laserBeam_helper(ProjectileLaser* self)
{
    const Vec4 velocity = self->velocity;
    const Vec4 from = self->position;
    Vec4 to = AddScaled(from, Vec3_Normalize(velocity), self->reachedLength);
    Query query(self->world);
    query.IgnoreList(self);
    if (!entityStrategyGruntbot_util(query.entry, &from, &to))
        return;
    for (int32_t i = query.entry->resultCount - 1; i >= 0; --i)
    {
        const CastHit& hit = query.First(i);
        if (!Takes(self, hit))
            continue;
        Entity* const entity = HitEntity(query.entry->results[i]);
        SetPosition(self, hit.position);
        Common_util_823A5608(self, &hit.position, &hit.normal);
        Common_util_823AC578(self, entity, &velocity, self->damageScale, &hit, self->contactFlags, nullptr);
        Common_util_824112C8(self, entity);
        TellBlockItExploded(self);
        SendFire(entity, self->burnTime);
    }
}

// 0x82415CE8
void EntityAvatarProjectileLaser_Slot18(AvatarProjectile* projectile)
{
    constexpr int32_t kParam4 = 4;
    constexpr int32_t kParam7 = 7;
    constexpr int32_t kLaw1746 = 1746;
    auto* const self = As<ProjectileLaser>(projectile);
    self->reachedLength = self->maxLength;
    UsesStr_laserBeam_helper(self);
    if (EffectInstance* const beam = FiringEffect(self, "laserBeam"))
    {
        beam->vf1(kParam4, std::bit_cast<uint32_t>(self->reachedLength));
        beam->vf1(kParam7, std::bit_cast<uint32_t>(self->frameTime * 5.0f));
    }
    entityAvatarProjectile_SetState(self, kProjectileState3);
    if (!self->firingBlock)
        return;
    Entity* const rider = Common_util_8254B988(self->firingBlock->vehicle);
    if (rider && Common_util_821F4D38(rider->world) == rider)
        EntityAvatarBuggyPolice_util(kLaw1746, rider, 0, 0, rider->targetBox);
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
        table->stepLaunched = EntityAvatarProjectileLaser_Slot17;
        table->stepFlight = EntityAvatarProjectileLaser_Slot18;
    });
    return &objectClass;
}

// LiquidSquirter, an egg's fields and init step.

// 0x82416270. Wets the first thing it hit since the last step.
void EntityAvatarProjectileLiquidSquirter_GetClass_callback_helper(ProjectileEgg* self)
{
    const Vec4 velocity = self->velocity;
    Query query(self->world);
    query.IgnoreList(self);
    if (!query.Cast(self->previousPosition, self->position, self->radius))
        return;
    const CastHit& hit = query.First(0);
    Common_util_82542860(hit.body, &hit.position, &velocity, self->damageScale, kXboxFrameTime);
    Common_util_823AC578(self, HitEntity(query.entry->results[0]), &velocity, self->damage, &hit, self->contactFlags, nullptr);
    TellBlockItExploded(self);
    entityAvatarProjectile_SetState(self, kProjectileState5);
}

// 0x82416180
void EntityAvatarProjectileLiquidSquirter_Slot18(AvatarProjectile* projectile)
{
    const Vec4 position = projectile->position;
    SetPosition(projectile, AddScaled(position, projectile->velocity, projectile->frameTime));
    projectile->previousPosition = position;
    const Vec4 moved = projectile->position;
    EntityAvatarProjectileLiquidSquirter_GetClass_callback_helper(As<ProjectileEgg>(projectile));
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
        table->handleMessage = j_entityAvatarProjectile_HandleMessage;
        table->stepFlight = EntityAvatarProjectileLiquidSquirter_Slot18;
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
void EntityAvatarProjectileMumboBombo_Slot13(AvatarProjectile* self, int32_t state, int32_t old)
{
    if (state == kProjectileState2)
    {
        StartFlight(self);
    }
    else if (state == kProjectileState3)
    {
        EndFlight(self);
        Common_util_823A5608(self, &self->hitPosition, &kZero);
    }
    entityAvatarProjectile_Slot13(self, state, old);
}

// 0x824166F0. It goes off on the last of its new contacts with flag 0x800000 that counts.
void EntityAvatarProjectileMumboBombo_GetClass_callback_helper(ProjectileMumboBombo* self)
{
    const CollisionContact* found = nullptr;
    ForContacts(self, [self, &found](const CollisionContact& contact, uint32_t flags) {
        if ((flags & kRecordFlag800000) && !(flags & kRecordOngoing) && TakesContact(self, contact))
            found = &contact;
        return false;
    });
    if (!found)
        return;
    auto* const entity = static_cast<Entity*>(found->otherEntity);
    NoteVehicle(self, entity);
    Common_util_824112C8(self, entity);
    self->hasGoneOff = 1;
}

// 0x82416548
void EntityAvatarProjectileMumboBombo_Slot15(AvatarProjectile* projectile)
{
    const Vec4 position = projectile->position;
    if (!IsRemote(projectile))
        EntityAvatarProjectileMumboBombo_GetClass_callback_helper(As<ProjectileMumboBombo>(projectile));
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
        table->handleMessage = MultiRef_callback_82415530;
        table->enterState = EntityAvatarProjectileMumboBombo_Slot13;
        table->stepFlightBeforePhysics = EntityAvatarProjectileMumboBombo_Slot15;
        table->stepIdle = MultiRef_callback_824165F0;
        table->stepFlight = entityAvatarProjectileGrenade_Slot18;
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
        Common_util_8239F790(&self->stuckSound, true, 0);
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
    Common_util_82356E58(&key, &FieldsOf(net)->attachedVehicleKey);
    if (!key.isValid)
        return nullptr;
    const MultiplayerObject* const other = Class821638AC_FindNetObj(net->party->netObjects, &key);
    return other ? reinterpret_cast<Entity*>(other->linkedObject) : nullptr;
}

// A vehicle it's stuck to broke up or merged: it lets go, and takes the one its constraint is on now.
void FollowVehicle(ProjectileRustbin* self, void* message)
{
    TellDetached(self);
    actorBody_util_8253C800(&self->constraint, message);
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
    self->unkDB8 = own->unk26C;
    self->breakThreshold = own->breakThreshold;
    self->unkDB4 = own->unk268;
    self->rustDamageInterval = own->rustDamageInterval;
    self->rustDamageRow = Common_util_82384E78(&world->collisionEffects, own->rustDamageRowName);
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
void entityAvatarProjectileRustbin_InitClass_callback_helper(ProjectileRustbin* self)
{
    const bool remote = IsRemote(self);
    Common_util_82223698(self, kCalloutHit, nullptr);
    if (!remote)
        entityAvatarProjectile_SetState(self, kProjectileState3);
}

// 0x824184B8
void entityAvatarProjectileRustbin_HandleMessage(Object* object, void* message)
{
    auto* const self = As<ProjectileRustbin>(object);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgHitByActor:
    case kMsgRustBallShouldExplode:
        entityAvatarProjectileRustbin_InitClass_callback_helper(self);
        break;
    case kObjMsgSceneAvatarRemoved:
        actorBody_util_8253C800(&self->constraint, message);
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
            Common_util_8238EAB0(&self->world->physics, self->gravityModifier);
            HavokReferencedObject_RemoveReference(self->gravityModifier);
            self->gravityModifier = nullptr;
        }
        break;
    case kObjMsgSceneRigidBodyRemoved:
        actorBody_util_8253C800(&self->constraint, message);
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
void j_entityAvatarProjectile_Slot5(Entity* entity, GameWorld* world)
{
    entityAvatarProjectile_Slot5(entity, world);
}

// 0x82418830
void entityAvatarProjectileRustbin_Slot6(Entity* entity, GameWorld* world)
{
    actor_util(&static_cast<ProjectileRustbin*>(entity)->constraint);
    entityAvatarProjectile_Slot6(entity, world);
}

// 0x82418878. The torpedile's too.
void entityAvatarProjectileRustbin_Slot13(AvatarProjectile* self, int32_t state, int32_t old)
{
    if (state == kProjectileState2)
        StartFlight(self);
    entityAvatarProjectile_Slot13(self, state, old);
}

// 0x824188E8
void entityAvatarProjectileRustbin_Slot16(AvatarProjectile* projectile)
{
    EndFlight(projectile);
    LetGo(As<ProjectileRustbin>(projectile));
}

// 0x82418A30
void entityAvatarProjectileRustbin_Slot17(AvatarProjectile* projectile)
{
    StartFlight(projectile);
    As<ProjectileRustbin>(projectile)->isStuck = 0;
    entityAvatarProjectile_SetState(projectile, kProjectileState2);
}

// 0x82418EF0. On the other machines it only stops where it runs into a vehicle.
void entityAvatarProjectileRustbin_InitClass_callback_helper_82418EF0(ProjectileRustbin* self)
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
void entityAvatarProjectileRustbin_InitClass_callback_helper_82418FF8(ProjectileRustbin* self)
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
        entityAvatarProjectileRustbin_util(&self->constraint, self, nullptr, self->stuckTo, &point, 1, self->breakThreshold,
                                           self->unkDB4, self->unkDB8);
        Common_util_824112C8(self, self->stuckTo);
        TellAttached(self);
        self->holdsFlightTime = 1;
        EntityAvatarProjectileNetObj* const net = Net(self);
        if (net && NetObj_IsLocal(net) && self->stuckTo->netObject)
        {
            const NetObjKey key = self->stuckTo->netObject->key;
            Common_util_82356EC0(&FieldsOf(net)->attachedVehicleKey, &key);
        }
        if (self->stickCue)
            World_PlayCue(world, &self->stickCue, &self->position, nullptr, 1.0f);
        if (self->stuckCue && !AudioEmitter_IsPlaying(&self->stuckSound))
            Common_util_82261608(&world->audioWorkspace, &self->stuckSound, &self->stuckCue, self, kSoundPoint, nullptr, nullptr,
                                 1.0f);
        break;
    }
    if (touched)
    {
        EndFlight(self);
        if (!self->isStuck)
        {
            self->stuckTo = nullptr;
            Common_util_823A5608(self, &point, &kUp);
            entityAvatarProjectile_SetState(self, kProjectileState3);
        }
    }
    else if (skipped)
    {
        PullBack(self, end);
    }
}

// 0x82418AA0
void entityAvatarProjectileRustbin_Slot18(AvatarProjectile* projectile)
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
        const bool done = entityAvatarProjectileRustbin_util_8253C9B0(&self->constraint) || self->constraint.needsRemake;
        if (!self->stuckTo || !done)
            entityAvatarProjectile_SetState(self, kProjectileState3);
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
        entityAvatarProjectileRustbin_InitClass_callback_helper_82418EF0(self);
    else
        entityAvatarProjectileRustbin_InitClass_callback_helper_82418FF8(self);
    entityAvatarProjectile_UpdateWaterEntry(self);
    self->previousPosition = position;
    Common_util_823A7DB0(self, &self->flightEffects);
    if (self->ownerHit)
        EndFlight(self);
}

// 0x82418E20
void entityAvatarProjectileRustbin_Slot19(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileRustbin>(projectile);
    StopSound(self);
    EndFlight(self);
    StopBeam(self);
    LetGo(self);
    entityAvatarProjectile_SetState(self, kProjectileState5);
}

// 0x82418970
void entityAvatarProjectileRustbin_Slot20(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileRustbin>(projectile);
    StopSound(self);
    StopBeam(self);
    EndFlight(self);
    LetGo(self);
    entityAvatarProjectile_Slot20(self);
}

// 0x82418298
void entityAvatarProjectileRustbin_InitClass(AvatarProjectileClass* objectClass)
{
    entityAvatarProjectile_InitClass(objectClass);
    objectClass->getSize = entityAvatarProjectileRustbin_GetSize;
    objectClass->init = entityAvatarProjectileRustbin_Init;
    objectClass->destroy = entityAvatarProjectileRustbin_Destroy;
    objectClass->handleMessage = entityAvatarProjectileRustbin_HandleMessage;
    objectClass->step = j_entityAvatarProjectile_Slot5;
    objectClass->stepAfterPhysics = entityAvatarProjectileRustbin_Slot6;
    objectClass->enterState = entityAvatarProjectileRustbin_Slot13;
    objectClass->stepIdle = entityAvatarProjectileRustbin_Slot16;
    objectClass->stepLaunched = entityAvatarProjectileRustbin_Slot17;
    objectClass->stepFlight = entityAvatarProjectileRustbin_Slot18;
    objectClass->stepExploding = entityAvatarProjectileRustbin_Slot19;
    objectClass->stepTimedOut = entityAvatarProjectileRustbin_Slot20;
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
    self->seekAngle = own->seekAngle;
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
        entityAvatarProjectile_SetState(self, kProjectileState4);
    }
    entityAvatarProjectile_HandleMessage(object, message);
}

// 0x82419F10. Looks for a target ahead.
void entityAvatarProjectileTorpedile_InitClass_callback_helper_82419F10(ProjectileTorpedile* self)
{
    constexpr float kAngle = 0.78539819f; // flt_82DA32F4
    const Vec4 position = self->position;
    const Vec4 forward = Forward(self);
    float found = 0.0f;
    self->target = entityAvatarProjectileTorpedile_util(self, &position, &forward, self->seekAngle * 0.5f, kAngle, &found,
                                                        self->targetKinds, self->targetSearchFlags, self->shooterKind);
}

// 0x82419C40. Turns toward its target, if it has one, and flies on.
void entityAvatarProjectileTorpedile_InitClass_callback_helper_82419C40(ProjectileTorpedile* self)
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
void entityAvatarProjectileTorpedile_Slot15(AvatarProjectile* projectile)
{
    constexpr float kLookTime = 0.25f;
    auto* const self = As<ProjectileTorpedile>(projectile);
    const bool remote = IsRemote(self);
    if (self->turnRate == 0.0f)
    {
        const float time = self->frameTime;
        float angles[3];
        Common_util_82217FD0(self, angles);
        angles[0] = WrapNearest(time * 12.566371f + angles[0]);
        angles[1] = 0.0f;
        angles[2] = WrapNearest(time * kTwoPi);
        Common_util_82224670(self, angles, 0);
        self->target = nullptr;
    }
    else if (!self->target && !remote && self->seekDelay != 0.0f)
    {
        self->seekDelay = std::max(self->seekDelay - self->frameTime, 0.0f);
        if (self->seekDelay == 0.0f)
        {
            entityAvatarProjectileTorpedile_InitClass_callback_helper_82419F10(self);
            self->seekDelay = kLookTime;
        }
    }
    if (!remote)
        entityAvatarProjectileTorpedile_InitClass_callback_helper_82419C40(self);
    if (self->ownerTimedOut)
        entityAvatarProjectile_SetState(self, kProjectileState4);
    Common_util_823A7DB0(self, &self->flightEffects);
}

// 0x82419928
void entityAvatarProjectileTorpedile_Slot17(AvatarProjectile* self)
{
    StartFlight(self);
    entityAvatarProjectile_SetState(self, kProjectileState2);
}

// 0x82419990
void entityAvatarProjectileTorpedile_InitClass_callback_helper(ProjectileTorpedile* self)
{
    StopAtHit(self, 0.40000001f);
}

// 0x824197A8
void entityAvatarProjectileTorpedile_Slot18(AvatarProjectile* self)
{
    if (!IsRemote(self))
        entityAvatarProjectileTorpedile_InitClass_callback_helper(As<ProjectileTorpedile>(self));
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
    objectClass->enterState = entityAvatarProjectileRustbin_Slot13;
    objectClass->stepFlightBeforePhysics = entityAvatarProjectileTorpedile_Slot15;
    objectClass->stepIdle = MultiRef_callback_824165F0;
    objectClass->stepLaunched = entityAvatarProjectileTorpedile_Slot17;
    objectClass->stepFlight = entityAvatarProjectileTorpedile_Slot18;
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
    WorldPartFE8_Entry* decals = world->decalEntries;
    while (decals && decals->type != kDecalType)
        decals = decals->next;
    if (!decals)
        decals = FnTable821007C8_util_82331788(world, &g_scorchDecalVertexShaderId, &g_scorchDecalPixelShaderId, &g_scorchMarkTextureId, nullptr,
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
    FnTable821007C8_util_821CE068(decals, &matrix.r[0].x, size, 2.5f, size, 0.80000001f, time, life, 0.1f, 0.0f, 0);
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
void entityAvatarProjectileWeldarsBreath_Slot17(AvatarProjectile* projectile)
{
    auto* const self = As<ProjectileWeldarsBreath>(projectile);
    self->currentRadius = self->startRadius;
    Entity* const shooter = self->firedFrom;
    VehicleBlock* const block = self->firingBlock;
    entityAvatarProjectile_SetState(self, kProjectileState2);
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
void entityAvatarProjectileWeldarsBreath_Slot15_helper(ProjectileWeldarsBreath* self)
{
    const float time = self->frameTime;
    const Vec4 position = self->position;
    self->previousPosition = position;
    SetPosition(self, AddScaled(position, self->flightVelocity, time));
    self->currentRadius += (self->endRadius - self->startRadius) / self->flightTime * time;
}

// 0x8241A240
void entityAvatarProjectileWeldarsBreath_Slot15(AvatarProjectile* projectile)
{
    entityAvatarProjectileWeldarsBreath_Slot15_helper(As<ProjectileWeldarsBreath>(projectile));
}

// 0x8241A250. Burns all it reached since the last step but its own kind, half the time with a scorch mark.
void entityAvatarProjectileWeldarsBreath_Slot18_helper(ProjectileWeldarsBreath* self)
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
            Common_util_824112C8(self, entity);
            if (!hit)
            {
                Common_util_823A5608(self, &first.position, &first.normal);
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
        Common_util_823AA040(&self->explosion.reachedEntities, self->world, self->firedFrom, 1);
    self->hitPosition = self->position;
    entityAvatarProjectile_SetState(self, kProjectileState3);
}

// 0x8241A248
void entityAvatarProjectileWeldarsBreath_Slot18(AvatarProjectile* projectile)
{
    entityAvatarProjectileWeldarsBreath_Slot18_helper(As<ProjectileWeldarsBreath>(projectile));
}

// 0x8241A078
void entityAvatarProjectileWeldarsBreath_InitClass(AvatarProjectileClass* objectClass)
{
    entityAvatarProjectile_InitClass(objectClass);
    objectClass->getSize = entityAvatarProjectileWeldarsBreath_GetSize;
    objectClass->init = entityAvatarProjectileWeldarsBreath_Init;
    objectClass->destroy = ObjectClass_DoNothing;
    objectClass->handleMessage = j_entityAvatarProjectile_HandleMessage;
    objectClass->step = entityAvatarProjectile_Slot5;
    objectClass->stepAfterPhysics = entityAvatarProjectile_Slot6;
    objectClass->stepFlightBeforePhysics = entityAvatarProjectileWeldarsBreath_Slot15;
    objectClass->stepLaunched = entityAvatarProjectileWeldarsBreath_Slot17;
    objectClass->stepFlight = entityAvatarProjectileWeldarsBreath_Slot18;
}

// 0x8241A030
const AvatarProjectileClass* EntityAvatarProjectileWeldarsBreath_GetClass()
{
    static const AvatarProjectileClass objectClass = MakeTable(entityAvatarProjectileWeldarsBreath_InitClass);
    return &objectClass;
}
