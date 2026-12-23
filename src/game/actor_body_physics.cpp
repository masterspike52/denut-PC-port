#include "game/actor_body_physics.h"

#include <algorithm>
#include <cmath>
#include <new>

#include "core/array.h"
#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "core/thread_context.h"
#include "game/actuator.h"
#include "game/avatar_callouts.h"
#include "game/collision_attach.h"
#include "game/entity_math.h"
#include "game/game_mode.h"
#include "game/hud_indicators.h"
#include "game/level_shapes.h"
#include "game/mouse_spring.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/state_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_flight.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"

using namespace actor_state;

namespace
{
constexpr float kFarDistance = 0x1.FFFFDCp+127f; // flt_82109980
constexpr float kCastTolerance = 0x1p-23f;       // flt_82109800
constexpr float kTwoPi = 6.2831855f;
constexpr int32_t kShapeMemoryClass = 39;
constexpr int32_t kActionMemoryClass = 41;
constexpr int32_t kCharacterMemoryClass = 52;
constexpr int32_t kCapsuleSize = 64;
constexpr float kCapsuleMargin = 0.05f; // flt_82108A2C
constexpr uint8_t kPlayerEntity = 2;    // an entityKind
constexpr uint32_t kPropertyCharacter = 0x2011;
constexpr uint32_t kPropertyPlayerCharacter = 0x200C;
constexpr uint32_t kPropertyOtherCharacter = 0x200D;
constexpr uint32_t kProperty201D = 0x201D;
constexpr float kTriggerRest = 0.1254902f; // where trigger starts to count

// EntityAC8_6F8::flags.
constexpr uint32_t kPhysicsAssetShape = 0x1; // shape is its model's, not its own
constexpr uint32_t kPhysicsFlag2 = 0x2;
constexpr uint32_t kPhysicsFindGround = 0x4; // looks for the ground each step, into ground
constexpr uint32_t kPhysicsNoCollision = 0x8;
constexpr uint32_t kPhysicsKeepInverse = 0x20;
constexpr uint32_t kPhysicsPlayer = 0x60;
constexpr uint32_t kPhysicsClimbSteps = 0x80;
constexpr uint32_t kPhysicsLayer6 = 0x400;

// EntityAC8_6F8_180::flags.
constexpr uint32_t kCarryTowards = 0x1; // goes to targetPosition
constexpr uint32_t kCarryTurn = 0x2;    // turns to heldRotation or targetRotation
constexpr uint32_t kCarryTurned = 0x4;  // did, the step before
constexpr uint32_t kCarryFlip = 0x8;    // counts flipStepsLeft down to a flip
constexpr uint32_t kCarryRest = 0x200;  // stays low

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}
Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}
Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}
float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec4 Conjugate(const Vec4& q)
{
    return Vec4{-q.x, -q.y, -q.z, q.w};
}
// A turn about y by the angle.
Vec4 YawRotation(float angle)
{
    float sine;
    float cosine;
    Math_SinCos(angle * 0.5f, &sine, &cosine);
    return Vec4{0.0f, sine, 0.0f, cosine};
}

// The body's rotation at its world's current time.
Vec4 BodyRotation(void* body)
{
    Matrix44 transform;
    Common_util_82967110(HavokEntity_Motion(body), Common_util_8295F158(HavokEntity_World(body)), &transform);
    Vec4 rotation;
    hkQuaternion_setFromRotation(&rotation, &transform);
    return rotation;
}
float BodyMass(void* body)
{
    return hkpRigidBody_getMass(HavokEntity_Motion(body));
}

void ClearHit(CastHit* hit)
{
    hit->isHit = 0;
    hit->entity = nullptr;
    hit->contactFlags = 0;
    hit->body = nullptr;
    hit->part = 0;
}

// A world query skipping one thing, let go of as the callers do.
struct Query
{
    Query(GameWorld* world, void* skip) : entry(Common_util_8223A330(world->queries))
    {
        *static_cast<void**>(InlineArray_Push(&entry->ignored)) = skip;
    }
    ~Query()
    {
        entry->ignored.count = 0;
        entry->ignored.end = entry->ignored.data;
        entry->world->objectGrid.slotsInUse[entry->slot] = 0;
    }
    const CastHit& First() const
    {
        return *reinterpret_cast<const CastHit*>(entry->results[0].hits->begin);
    }

    WorldQuery* entry;
};

// Adds the action to this thread's world, unless the block still has it queued to go: then it just stays.
void AddAction(WorldPhysics* block, void* action)
{
    for (void** queued = InlineArray_Begin<void*>(block->actionsToRemove); queued < InlineArray_End<void*>(block->actionsToRemove);
         ++queued)
    {
        if (*queued == action)
        {
            InlineArray_Remove(&block->actionsToRemove, queued);
            return;
        }
    }
    hkpWorld_AddAction(t_threadContext.world, action);
}

// Tells what's held, or no longer held, that the wrench has it.
void SetListenerHeld(const EntityAC8_6F8_180* carry, bool held)
{
    CollisionInfoListener* const listener = avatar_util_82226410(carry->heldEntity, carry->heldBody)->listener;
    if (!listener)
        return;
    listener->scalesMass = held;
    listener->inverseMassScale = held ? 10.0f : 1.0f;
    listener->otherInverseMassScale = 1.0f;
}

// The nearest hit of a capsule cast down onto a step (vtable 0x82115BF4).
class StepCollector final : public HavokCdPointCollector
{
public:
    // 0x82342268
    void vf1(const HavokCdPoint* point) override
    {
        const HavokCdBody* body = point->hitBody;
        while (const HavokCdBody* const parent = HavokCdBody_Parent(body))
            body = parent;
        void* const entity = HavokCollidable_Entity(body);
        if (!entity || entity == castBody)
            return;
        earlyOutDistance = point->normal.w;
        hasHit = 1;
        hitNormal = point->normal;
        hitBody = entity;
    }

    void* castBody = nullptr; // 0x08, the body cast
    int32_t hasHit = 0;       // 0x0C, set by a hit
    Vec4 hitNormal{};         // 0x10, its normal
    void* hitBody = nullptr;  // 0x20, the entity hit
};

// Moves towards zero by the step, stopping there.
float CountDown(float time, float step)
{
    return time != 0.0f ? std::max(time - step, 0.0f) : time;
}

// Asks what's held to flip upright, and keeps it from turning for a second once it has.
void SendFlip(EntityAC8_6F8* physics, EntityAC8_6F8_180* carry)
{
    Entity* const holder = physics->body->entity;
    WorldMessageFlip message{};
    WorldMessage_Init(&message, kObjMsgAvatarFlip);
    message.body = carry->heldBody;
    message.flipper = holder;
    message.unk08 = 1;
    message.unk10 = carry->unk3D == 0;
    float yaw;
    if (const PlayerCamera* const camera = holder->camera)
    {
        yaw = Common_util_82233DE8(camera);
        message.flipperPosition = camera->camera.position;
    }
    else
    {
        message.flipperPosition = holder->position;
        if (!Vector3_ToYaw(&yaw, Sub(HavokEntity_CenterOfMass(carry->heldBody), physics->entity->position)))
        {
            float angles[3];
            Common_util_82217FD0(physics->entity, angles);
            yaw = angles[1];
        }
    }
    message.rotation = YawRotation(yaw);
    message.unk0C = carry->unk3D;
    Send(carry->heldEntity, &message);
    if (message.wasFlipped)
    {
        carry->turnDelay = 1.0f;
        WorldMessage flipped{};
        WorldMessage_Init(&flipped, kObjMsgActorFlippedObject);
        Send(message.flipper, &flipped);
    }
}

// Moves the spring's goal, bobbing, and sets its strength.
void StepSpring(EntityAC8_6F8* physics, EntityAC8_6F8_180* carry)
{
    Entity* const entity = physics->entity;
    if (Flag(physics->body, kActorBodyFlagIsWalking))
        carry->holdDistance = 0.0f;
    void* const held = carry->heldBody;
    const bool towards = carry->flags & kCarryTowards;
    float lift = (carry->flags & kCarryRest) ? 0.0f : Math_Remap(physics->trigger, kTriggerRest, 1.0f, 0.0f, 1.0f);
    float arc = 0.0f;
    float distance = -1.0f;
    if (towards)
    {
        const Vec4 gap = Sub(carry->targetPosition, HavokEntity_CenterOfMass(held));
        distance = std::sqrt(gap.x * gap.x + gap.z * gap.z);
        const float far = Math_Remap(distance, 1.0f, 10.0f, 0.0f, 1.0f);
        lift *= far;
        if (distance > 1.0f)
            arc = Math_Sin_8221C130(far * kPi) * 2.5f;
    }
    float height = carry->holdHeight * lift;
    Vec4 goal = EntityBodyHuman_util_82343A30(carry, physics->body->entity, held, height, carry->holdDistance);
    Vec4 rotation = carry->heldRotation;
    if (towards)
    {
        height += arc;
        goal = Add(carry->holdPosition,
                   Scale(Sub(carry->targetPosition, carry->holdPosition), Math_Remap(distance, 1.0f, 10.0f, 0.12f, 0.04f)));
        goal.y = carry->targetPosition.y + height;
        if (carry->flags & kCarryTurn)
            rotation = carry->targetRotation;
        else
            carry->flags &= ~kCarryFlip;
    }
    else
    {
        carry->flags &= ~kCarryFlip;
    }
    SetListenerHeld(carry, towards);

    if (!(carry->flags & kCarryTurn) && carry->turnDelay == 0.0f)
    {
        const Vec4 current = BodyRotation(held);
        EntityBodyHuman_util_823678E8(&rotation, &current);
        carry->flags |= kCarryTurn;
    }
    if (!(carry->flags & kCarryRest))
    {
        ClearHit(&carry->ground);
        EntityBodyHuman_shared_helper(physics, carry, &goal);
        if (carry->ground.isHit)
        {
            const float gap = HavokEntity_CenterOfMass(held).y - height - carry->ground.position.y;
            if (gap < lift * 2.5f)
                goal.y += lift * 2.5f - gap;
        }
    }
    carry->bobAngle += entity->frameTime * 5.2359877f;
    if (carry->bobAngle >= kTwoPi)
        carry->bobAngle -= kTwoPi;
    goal.y += Math_Sin_8221C130(carry->bobAngle) * 0.1f;
    EntityBodyHuman_util_82338BC8(carry->spring, &goal);
    carry->holdPosition = goal;

    const bool local = IsLocal(entity);
    if (local)
    {
        const float weightless = Math_Remap(carry->easeTimeLeft, carry->easeTime, 0.0f, 0.0f, 1.0f);
        const Vec4 force = Scale(HavokWorld_Gravity(HavokEntity_World(held)), -(BodyMass(held) * weightless));
        Common_util_82256130(held, entity->frameTime, &force);
    }
    float strength = Math_Remap(BodyMass(held), carry->fullStrengthMass, carry->leastStrengthMass, 60.0f, 15.0f);
    if (towards)
        strength = std::max(strength, 0.0f);
    carry->spring->maxAcceleration = local ? Math_Remap(carry->easeTimeLeft, 0.0f, carry->easeTime, strength, 0.0f) : 0.0f;

    if (carry->flipStepsLeft)
    {
        if (carry->flags & kCarryTurned)
            ++carry->flipStepsLeft;
        carry->flags |= kCarryFlip;
    }
    if (carry->flags & kCarryFlip)
        carry->flags &= ~kCarryTurn;
    if (Entity* const object = carry->heldEntity; object && IsLocal(object))
    {
        if (carry->flags & (kCarryTurn | kCarryTurned))
        {
            object->hasNewTarget = 0;
            object->stopsActuator = 1;
            object->holdsTarget = 0;
        }
        if (carry->flags & kCarryTurn)
        {
            object->targetRotation = rotation;
            object->targetAngularDamping = 1.0f;
            object->hasNewTarget = 1;
            object->targetTorqueSmoothing = 0.25f;
            object->movesToTarget = 0;
            object->targetAngularPeriod = 0.14f;
            object->turnsToTarget = 1;
        }
    }
    if (held && carry->flipStepsLeft == 1 && !(carry->flags & kCarryTurn))
        SendFlip(physics, carry);

    const Entity* const holder = physics->body->entity;
    if (Common_util_82206CB0(holder) && carry->easeTimeLeft > 0.0f)
    {
        RumbleMotors& pad = g_rumbleMotors[holder->player->padIndex];
        pad.requestedLevels[0] = std::max(pad.requestedLevels[0], 0.2f);
        pad.requestedLevels[1] = std::max(pad.requestedLevels[1], 0.3f);
    }
    carry->easeTimeLeft = CountDown(carry->easeTimeLeft, entity->frameTime);
    carry->turnDelay = CountDown(carry->turnDelay, entity->frameTime);
}
} // namespace

// 0x82369A20
float Vector3_AngleBetween(const Vec4& a, const Vec4& b)
{
    float lengths = std::sqrt(Dot3(a, a)) * std::sqrt(Dot3(b, b));
    if (lengths < 1e-6f)
        return 0.0f;
    const float dot = Dot3(a, b);
    lengths = std::max(lengths, std::fabs(dot));
    return Math_Acos(dot / lengths);
}

// 0x8225AF30
Vec4 HavokActionAngularDashpot_util(const Vec4& rotation)
{
    const Vec4 axis = Scale(rotation, 1.0f / std::sqrt(Dot3(rotation, rotation)));
    return rotation.w < 0.0f ? Scale(axis, -1.0f) : axis;
}

// 0x823422E0
EntityAC8_6F8* EntityBodyHuman_GetClass_callback_helper_823422E0(EntityAC8* body, float height, float radius,
                                                                 float step, float maxForce, float angle, float decay,
                                                                 int32_t flag2, int32_t flag4)
{
    Entity* const entity = body->entity;
    auto* const physics = static_cast<EntityAC8_6F8*>(Mem_AllocZeroed(sizeof(EntityAC8_6F8)));
    physics->body = body;
    physics->entity = entity;
    if (entity->entityKind == kPlayerEntity)
        physics->carry = static_cast<EntityAC8_6F8_180*>(Mem_AllocZeroed(sizeof(EntityAC8_6F8_180)));
    physics->turn = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    physics->targetTurn = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    if (flag2)
        physics->flags |= kPhysicsFlag2;
    if (flag4)
        physics->flags |= kPhysicsFindGround;
    if (entity->entityKind == kPlayerEntity)
        physics->flags |= kPhysicsPlayer;
    ClearHit(&physics->ground);
    physics->height = height;
    physics->radius = radius;
    physics->stepHeight = step;
    physics->maxSlope = angle;
    physics->maxPushForce = maxForce <= 0.0f ? 10000.0f : maxForce;
    physics->pushDecay = decay;
    physics->stepPusher = nullptr;
    physics->decayingPusher = nullptr;
    physics->pushForceScale = 1.0f;
    physics->stepPush = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    physics->decayingPush = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    if (physics->carry)
    {
        physics->carry->fullStrengthMass = 1.0f;
        physics->carry->leastStrengthMass = 1.0f;
    }
    entity->collisionFlags |= 8;
    entity->collisionInfo.flags &= ~0xCu;
    return physics;
}

// 0x82342470
void actorBody_CreateCapsuleRigidBody(GameWorld* world, EntityAC8_6F8* physics, const Vec4* position)
{
    Entity* const entity = physics->entity;
    if (const HavokAsset* const asset = entity->havokAsset; asset && asset->loaderKind == 1)
    {
        physics->shapeMargin = kCapsuleMargin;
        physics->shape = reinterpret_cast<const HavokReferencedObject*>(Caff_Pointer(asset->mainObject));
        physics->flags |= kPhysicsAssetShape;
    }
    if (!physics->shape)
    {
        const float top = std::max(physics->height - (physics->radius + kCapsuleMargin) * 2.0f, 0.01f);
        void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kCapsuleSize, kShapeMemoryClass);
        static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kCapsuleSize;
        HavokReferencedObject* const shape =
            hkpCapsuleShape_ctor(memory, Vec4{0.0f, top, 0.0f, 0.0f}, Vec4{0.0f, 0.0f, 0.0f, 0.0f},
                                 physics->radius - kCapsuleMargin);
        physics->shapeMargin = physics->radius;
        physics->shape = shape;
    }

    void* const havokWorld = t_threadContext.world;
    HavokCharacterRigidBodyCinfo info{};
    info.filterInfo = 5;
    info.shape = physics->shape;
    info.rotation = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    info.mass = entity->mass;
    info.friction = 0.0f;
    info.maxLinearVelocity = 1000.0f;
    info.allowedPenetration = -0.1f;
    info.maxSlope = Math_Acos(0.5f);
    info.maxForce = physics->maxPushForce;
    info.unk58 = 10.0f;
    info.unk5C = 1.0f;
    info.unk60 = 0;
    info.debugColour = 0xA0FF0000;
    physics->world = world;
    info.position = Add(Vec4{position->x, position->y, position->z, 0.0f}, EntityBodyHuman_util_82342B90(physics));
    const Vec4 gravity = HavokWorld_Gravity(havokWorld);
    const Vec4 up{-gravity.x, -gravity.y, -gravity.z, gravity.w};
    info.up = Scale(up, 1.0f / std::sqrt(Dot3(up, up)));

    void* const memory =
        hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(EntityAC8_6F8_54), kCharacterMemoryClass);
    physics->characterBody = new (memory) EntityAC8_6F8_54(&info);
    physics->characterBody->memSizeAndFlags = sizeof(EntityAC8_6F8_54);
    void* const capsule = physics->characterBody->rigidBody;
    HavokEntity_SetUserData(capsule, entity);
    hkpWorldObject_AddProperty(capsule, kPropertyCharacter, 1);
    const Entity* const own = physics->body->entity;
    const bool player = own->entityKind == kPlayerEntity || Common_util_82206CB0(own) || (own->actorFlags & 1);
    hkpWorldObject_AddProperty(capsule, player ? kPropertyPlayerCharacter : kPropertyOtherCharacter, 1);
    if (Common_util_82206CB0(own))
        hkpWorldObject_AddProperty(capsule, kProperty201D, 1);
    hkpWorld_AddEntity(havokWorld, capsule, 1);
    if (physics->flags & kPhysicsKeepInverse)
    {
        const Matrix44 transform = HavokRigidBody_Transform(capsule);
        hkTransform_setInverse(&physics->inverseTransform, &transform);
    }
    if (!(physics->flags & kPhysicsAssetShape))
        HavokReferencedObject_RemoveReference(
            const_cast<HavokReferencedObject*>(physics->shape));
    avatar_AddBodyContactListener(entity, capsule, nullptr);
}

// 0x823427F0
void EntityBodyHuman_UpdateCollisionFilter(EntityAC8_6F8* physics, void* capsule)
{
    EntityAC8_6F8_54_0C* const listener = physics->characterBody->contactListener;
    listener->maxForce = physics->pushForceScale * physics->maxPushForce;
    listener->gripsLeaningContacts = (physics->flags >> 4) & 1;
    listener->gripLeanFrom = 0.5f;
    listener->gripLeanTo = 0.95f;
    if (physics->carry)
        listener->heldBody = physics->carry->heldBody;

    uint32_t layer;
    uint32_t flag;
    if (physics->body->noCollisionCount)
    {
        layer = 17;
        flag = kPhysicsNoCollision;
    }
    else if (physics->entity->usesLayerSix)
    {
        layer = 6;
        flag = kPhysicsLayer6;
    }
    else
    {
        layer = 5;
        flag = 0;
    }
    constexpr uint32_t kLayerFlags = kPhysicsNoCollision | kPhysicsLayer6;
    if (flag ? (physics->flags & flag) != 0 : !(physics->flags & kLayerFlags))
        return;
    HavokEntity_SetFilterInfo(capsule, layer);
    hkpWorld_UpdateCollisionFilterOnEntity(HavokEntity_World(capsule), capsule, 0, 1);
    physics->flags = (physics->flags & ~kLayerFlags) | flag;
}

// 0x82342948
void EntityBodyHuman_shared_82342948(EntityAC8_6F8* physics, float deltaTime)
{
    const float t = std::min(deltaTime * 3.3333333f, 1.0f);
    physics->offset = Add(physics->offset, Scale(Sub(physics->targetOffset, physics->offset), t));
    physics->turn = Quat_Slerp(physics->turn, physics->targetTurn, t);
}

// 0x82342AC8
int32_t EntityBodyHuman_GetClass_callback_helper_82342AC8(EntityAC8_6F8* physics, void* capsule)
{
    const EntityAC8* const body = physics->body;
    const Entity* const entity = body->entity;
    Vec4 middle = entity->position;
    middle.y += entity->modelScale * body->height * entity->scaleY * 0.5f;
    Vec4 push;
    const int32_t result = EntityBodyHuman_util_82232750(physics->world->level, capsule, &middle, &push, 0.0f);
    if (result)
        physics->decayingPush = Add(physics->decayingPush, Scale(push, 0.05f * (entity->frameTime * kXboxFrameRate)));
    return result;
}

// 0x82342B90
Vec4 EntityBodyHuman_util_82342B90(const EntityAC8_6F8* physics)
{
    const Entity* const entity = physics->entity;
    const Vec4 origin{entity->rotationOrigin.x, entity->rotationOrigin.y, entity->rotationOrigin.z, 0.0f};
    Vec4 place = physics->offset;
    place.y += physics->shapeMargin;
    return Add(origin, Quat_Rotate(entity->rotation, Sub(place, origin)));
}

// 0x823A9720
bool EntityBodyHuman_GetClass_callback_helper_823A9720(const void* world, const void* shape, const Matrix44* transform,
                                                       const HavokLinearCastInput* input)
{
    const Vec4* const bounds = HavokWorld_BroadPhaseBox(world);
    Vec4 start[2];
    HavokShape_GetAabb(shape, transform, 0.0f, start);
    Matrix44 moved = *transform;
    moved.r[3] = input->endPosition;
    Vec4 end[2];
    HavokShape_GetAabb(shape, &moved, 0.0f, end);
    const Vec4 low{std::min(start[0].x, end[0].x), std::min(start[0].y, end[0].y), std::min(start[0].z, end[0].z)};
    const Vec4 high{std::max(start[1].x, end[1].x), std::max(start[1].y, end[1].y), std::max(start[1].z, end[1].z)};
    return low.x >= bounds[0].x && low.y >= bounds[0].y && low.z >= bounds[0].z && bounds[1].x >= high.x &&
           bounds[1].y >= high.y && bounds[1].z >= high.z;
}

// 0x82342D28
Vec4 EntityBodyHuman_GetClass_callback_helper_82342D28(EntityAC8_6F8* physics, int32_t* stepped, const Vec4& from,
                                                       const Vec4& to, const Vec4& rotation)
{
    if (physics->stepHeight == 0.0f)
        return to;
    void* const capsule = physics->characterBody->rigidBody;
    Vec4 top = to;
    top.y = std::max(from.y, to.y) + physics->stepHeight;
    Vec4 end = to;
    if (physics->hasSteppedUp)
    {
        physics->hasSteppedUp = 0;
        end.y = std::min(end.y, physics->stepUpFrom);
    }
    const Vec4 turn = Quat_Multiply(rotation, physics->turn);
    Matrix44 transform;
    hkRotation_setFromQuaternion(&transform, &turn);
    transform.r[3] = top;
    HavokCollidable collidable;
    hkpCollidable_Ctor(&collidable, physics->shape, &transform);
    HavokLinearCastInput input{};
    input.endPosition = end;
    input.maxExtraPenetration = kCastTolerance;
    input.startTolerance = kCastTolerance;
    void* const havokWorld = HavokEntity_World(capsule);
    if (!EntityBodyHuman_GetClass_callback_helper_823A9720(havokWorld, physics->shape, &transform, &input))
        return to;

    StepCollector collector;
    collector.earlyOutDistance = kFarDistance;
    collector.castBody = capsule;
    int32_t starts;
    {
        const Query query(physics->world, physics->entity);
        hkpGroupFilter_SetLayer16Collisions(&physics->world->physics, query.entry->collisionLayers & 0xFFEFFFDF);
        HavokCollidable_SetFilterInfo(&collidable, 16);
        const WorldQueryIgnored ignore = WorldQuery_Ignore(query.entry);
        starts = World_LinearCastStarts(havokWorld, &collidable, &input, &collector, query.entry->results, &ignore);
    }
    if (starts || !collector.hasHit)
        return to;
    if (collector.hitNormal.y <= (Flag(physics->body, kActorBodyFlagIsOnTheFloor) ? 0.18f : 0.5f))
        return to;
    physics->stepUpFrom = to.y;
    *stepped = 1;
    physics->hasSteppedUp = 1;
    return Add(top, Scale(Sub(end, top), collector.earlyOutDistance));
}

// 0x82213438
void EntityBodyHuman_GetClass_callback_helper_82213438(EntityAC8_6F8* physics, float deltaTime, const Vec4& position,
                                                       const Vec4& rotation)
{
    if (physics->carry)
        EntityBodyHuman_shared(physics);
    EntityAC8* const body = physics->body;
    void* const capsule = physics->characterBody->rigidBody;
    EntityBodyHuman_UpdateCollisionFilter(physics, capsule);
    EntityBodyHuman_shared_82342948(physics, deltaTime);
    const bool unpushed = body->isUnpushed || body->wasUnpushed;
    if (!unpushed)
        EntityBodyHuman_GetClass_callback_helper_82342AC8(physics, capsule);
    const Vec4 current = BodyRotation(capsule);
    const Vec4 at = Common_util_8234ABB0(capsule);

    if (physics->flags & kPhysicsFindGround)
    {
        ClearHit(&physics->ground);
        const Vec4 from = at;
        Vec4 to = at;
        to.y -= 10.0f;
        bool hit;
        {
            const Query query(physics->world, physics->entity);
            hit = Common_util_82241C30(query.entry, &from, &to, 4, 0, 0) == 1;
            if (hit)
                physics->ground = query.First();
        }
        void* const ground = physics->ground.body;
        if (hit && body->bodyMode == 2 && ground && !Flag(body, kActorBodyFlagIsOnTheFloor) &&
            Common_util_822397B0(body, 0.15f) && !HavokEntity_HasProperty(ground, kPropertyCharacter))
            physics->groundVelocity =
                Add(Vec3_Cross(HavokRigidBody_AngularVelocity(ground), Sub(to, HavokEntity_CenterOfMass(ground))),
                    HavokRigidBody_LinearVelocity(ground));
    }

    Vec4 target = Add(position, EntityBodyHuman_util_82342B90(physics));
    if (physics->flags & kPhysicsClimbSteps)
    {
        int32_t stepped = 0;
        target = EntityBodyHuman_GetClass_callback_helper_82342D28(physics, &stepped, at, target, rotation);
    }
    else
    {
        physics->hasSteppedUp = 0;
    }
    const CastHit& floor = body->contacts[0];
    if (Flag(body, kActorBodyFlagIsStandingOnCharacter) && floor.isHit && floor.entity)
    {
        // Slides off whoever it stands on.
        Vec4 away = Sub(target, static_cast<const Entity*>(floor.entity)->position);
        away.y = 0.0f;
        away = away.x == 0.0f && away.z == 0.0f ? Vec4{0.0f, 0.0f, 1.0f, 0.0f} : Vec3_Normalize(away);
        target = Add(target, Scale(away, deltaTime * 2.0f));
    }

    const Vec4 turn =
        Quat_Normalize(Quat_Multiply(Quat_Multiply(rotation, physics->turn), Conjugate(current)));
    const float angle = Math_AcosClamped(std::fabs(turn.w)) * 2.0f;
    Vec4 angularVelocity{0.0f, 0.0f, 0.0f, 0.0f};
    if (angle >= 0.001f)
        angularVelocity = Scale(HavokActionAngularDashpot_util(turn), angle / deltaTime);
    Vec4 velocity = Scale(Sub(target, at), 1.0f / deltaTime);

    bool carried = Common_util_822012A8(body->entity);
    if ((physics->flags & kPhysicsKeepInverse) && Flag(body, kActorBodyFlagIsPushing) &&
        Flag(body, kActorBodyFlagIsOnTheFloor))
    {
        const CastHit& wall = body->contacts[1];
        if (wall.isHit && wall.body && floor.isHit && floor.body)
            carried = false;
    }
    if (carried)
        velocity = Add(velocity, physics->groundVelocity);
    if (unpushed)
    {
        physics->stepPush = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        physics->decayingPush = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    }
    else
    {
        velocity = Add(Add(velocity, physics->stepPush), physics->decayingPush);
        physics->stepPush = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        physics->decayingPush = Scale(physics->decayingPush, Frame_KeepOver(1.0f - physics->pushDecay, deltaTime));
    }

    bool driven = physics->entity->isHeld == 0;
    if (Flag(body, kActorBodyFlagIsInContainer) && !physics->entity->noCarryCount)
    {
        driven = false;
        const Vec4 weight = Scale(HavokWorld_Gravity(HavokEntity_World(capsule)), BodyMass(capsule));
        Common_util_82256130(capsule, deltaTime, &weight);
    }
    if (driven)
    {
        velocity = Add(velocity, HavokRigidBody_LinearVelocity(capsule));
        EntityBodyHuman_util_82223D10(physics->characterBody, &velocity, deltaTime);
        hkpRigidBody_setAngularVelocity(capsule, &angularVelocity);
    }
}

// 0x82232820
void EntityBodyHuman_GetClass_callback_helper_82232820(EntityAC8_6F8* physics, float deltaTime, const Vec4& position,
                                                       const Vec4& rotation)
{
    if (physics->carry)
        EntityBodyHuman_shared(physics);
    void* const capsule = physics->characterBody->rigidBody;
    EntityBodyHuman_UpdateCollisionFilter(physics, capsule);
    EntityBodyHuman_shared_82342948(physics, deltaTime);
    const Vec4 turn = Quat_Multiply(rotation, physics->turn);
    const Vec4 place = Add(position, EntityBodyHuman_util_82342B90(physics));
    Common_util_8296B078(capsule, &place);
    Common_util_8296B0C0(capsule, &turn);
    const Vec4 still{0.0f, 0.0f, 0.0f, 0.0f};
    EntityBodyHuman_util_82223D10(physics->characterBody, &still, deltaTime);
    hkpRigidBody_setAngularVelocity(capsule, &still);
    physics->hasSteppedUp = 0;
}

// 0x82343A30
Vec4 EntityBodyHuman_util_82343A30(const EntityAC8_6F8_180* carry, Entity* entity, void* held, float height,
                                   float distance)
{
    Vec4 low;
    Vec4 high;
    Common_util_82216F80(held, &low, &high);
    if (distance <= 0.0f)
    {
        const EntityAC8* const body = entity->body;
        const float half = std::max((high.x - low.x) * 0.5f, (high.z - low.z) * 0.5f);
        distance = body->entity->modelScale * body->radius * body->entity->scaleZ + half + 2.0f;
    }
    float angles[3];
    Common_util_82217FD0(entity, angles);
    const float yaw = carry->holdsBehind ? angles[1] + kPi : angles[1];
    Vec4 place = cameraModeGame_util_8221EEB8(entity->position, angles[0], yaw, distance);
    place.y += height;
    return place;
}

// 0x82343B78
void EntityBodyHuman_shared_helper(EntityAC8_6F8* physics, EntityAC8_6F8_180* carry, const Vec4* position)
{
    Vec4 from = HavokEntity_CenterOfMass(carry->heldBody);
    from.y -= carry->holdHeight - 0.5f;
    const Vec4 gap = Sub(*position, from);
    float yaw;
    if (gap.z * gap.z + gap.x * gap.x > 1.0f && Vector3_ToYaw(&yaw, gap))
    {
        Vec4 low;
        Vec4 high;
        Common_util_82216F80(carry->heldBody, &low, &high);
        const float half = std::max((high.x - low.x) * 0.5f, (high.z - low.z) * 0.5f);
        from = Common_util_82208AE8(from, yaw, half * 0.85f);
    }
    Vec4 to = from;
    to.y -= 10.0f;
    const Query query(physics->world, carry->heldBody);
    if (Common_util_82394E98(query.entry, &from, &to, 0.5f, 4, 0, 0, 0) == 1)
        carry->ground = query.First();
}

// 0x82338BC8
void EntityBodyHuman_util_82338BC8(HavokActionMouseSpring* spring, const Vec4* goal)
{
    constexpr float kMoved = 0.001f;
    const Vec4 move = Sub(*goal, spring->target);
    if (!(std::fabs(move.x) <= kMoved && std::fabs(move.y) <= kMoved && std::fabs(move.z) <= kMoved) &&
        HavokEntity_World(spring->entity))
        hkpEntity_Activate(spring->entity);
    spring->target = *goal;
}

// 0x823678E8
void EntityBodyHuman_util_823678E8(Vec4* out, const Vec4* rotation)
{
    const int32_t nearest = entityStateDriveVehicle_util_82367D30(*rotation);
    Vec4 axis = kBlockTurnZAxes[nearest];
    Vec4 local{0.0f, 0.0f, 1.0f, 0.0f};
    if (axis.x == 0.0f && std::fabs(axis.y) == 1.0f && axis.z == 0.0f)
    {
        axis = kBlockTurnYAxes[nearest];
        local = Vec4{0.0f, 1.0f, 0.0f, 0.0f};
    }
    Vec4 facing = Quat_Rotate(*rotation, local);
    facing.y = 0.0f;
    facing = Vec3_Normalize(facing);
    Vec4 turn = YawRotation(Vector3_AngleBetween(facing, axis));
    const Vec4 off = Sub(Quat_Rotate(turn, axis), facing);
    if (!(std::fabs(off.x) <= 0.01f && std::fabs(off.y) <= 0.01f && std::fabs(off.z) <= 0.01f))
        turn = Conjugate(turn);
    *out = Quat_Multiply(turn, kBlockTurns[nearest]);
}

// 0x821D2990
void EntityBodyHuman_shared(EntityAC8_6F8* physics)
{
    EntityAC8_6F8_180* const carry = physics->carry;
    if (carry->letsGo)
        Common_util_82343030(physics);
    if (carry->spring)
        StepSpring(physics, carry);
    if (carry->flags & kCarryTurn)
        carry->flags |= kCarryTurned;
    else
        carry->flags &= ~kCarryTurned;
    if (carry->flipStepsLeft > 0 && --carry->flipStepsLeft == 0)
        carry->unk3D = 0;
    carry->flags &= ~(kCarryTowards | kCarryTurn | kCarryRest);
}

// 0x82343188
void banjoactor_shared_82343188(EntityAC8_6F8* physics, const float* angles, bool rest, const Vec4& position)
{
    EntityAC8_6F8_180* const carry = physics->carry;
    if (angles)
    {
        carry->flags |= kCarryTurn;
        carry->targetRotation = Quat_Normalize(Quat_FromEuler(angles));
    }
    if (rest)
        carry->flags |= kCarryRest;
    carry->flags |= kCarryTowards;
    carry->targetPosition = position;
}

// 0x82343640
void UsesStr_Carry_MouseSpring(EntityAC8_6F8* physics)
{
    EntityAC8_6F8_180* const carry = physics->carry;
    Entity* const holder = physics->body->entity;
    void* const held = carry->heldBody;
    const Vec4 place = HavokEntity_CenterOfMass(held);
    const Vec4 point = HavokRigidBody_CenterOfMassLocal(held);
    Vec4 low;
    Vec4 high;
    Common_util_82216F80(held, &low, &high);
    carry->holdHeight = place.y - low.y;
    carry->holdDistance = Length3(Sub(holder->position, place));
    const Vec4 goal = EntityBodyHuman_util_82343A30(carry, holder, held, carry->holdHeight, carry->holdDistance);

    void* const memory =
        hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokActionMouseSpring), kActionMemoryClass);
    auto* const spring = new (memory) HavokActionMouseSpring(&point, &goal, held);
    spring->memSizeAndFlags = sizeof(HavokActionMouseSpring);
    carry->spring = spring;
    spring->name = "Carry MouseSpring";
    spring->maxAcceleration = 0.0f;
    AddAction(&physics->world->physics, spring);

    const Vec4 current = BodyRotation(held);
    EntityBodyHuman_util_823678E8(&carry->heldRotation, &current);
    hkpEntity_Activate(held);
    const float mass = BodyMass(held);
    carry->easeTimeLeft = Math_Remap(mass, carry->fullStrengthMass, carry->leastStrengthMass, 0.25f, 1.25f);
    carry->easeTime = carry->easeTimeLeft;
    carry->bobAngle = 0.0f;
    carry->turnDelay = 0.0f;
    carry->flags &= ~kCarryFlip;
    carry->holdPosition = goal;
    SetFlag(physics->body, kActorBodyFlagIsCarrying);
    physics->body->carrySpeedScale = Math_Remap(mass, carry->fullStrengthMass, carry->leastStrengthMass, 1.0f, 0.65f);
    if (carry->beam)
    {
        GravityGunBeam_Stop(carry->beam);
        carry->beam = nullptr;
    }
    if (carry->heldEntity)
    {
        struct CarryActionMessage : WorldMessage // objMsgId_Avatar_CarryActionAdded
        {
            Entity* heldEntity; // 0x04, what's held
            void* heldBody;     // 0x08, its body
        };
        carry->heldEntity->isHeld = 1; // the Xbox stores the holder; only whether it's set is read
        CarryActionMessage message{};
        WorldMessage_Init(&message, kMsgAvatarCarryActionAdded);
        message.heldEntity = carry->heldEntity;
        message.heldBody = held;
        Send(carry->heldEntity, &message);
        Send(physics->entity, &message);
        const Vec4 target = HavokEntity_CenterOfMass(held);
        Common_util_82216F80(held, &low, &high);
        const float size = Length3(Sub(low, high)) * 0.5f;
        const int32_t bolts = size > 12.0f ? 3 : size > 6.0f ? 2 : 1;
        carry->beam =
            new GravityGunBeam(physics->world, physics->entity, carry->heldEntity, 0, bolts, 1, true, &target, false);
    }
    Common_util_82223698(physics->entity, 68, nullptr);
}

// 0x82343030
void Common_util_82343030(EntityAC8_6F8* physics)
{
    EntityAC8_6F8_180* const carry = physics->carry;
    if (!carry)
        return;
    if (carry->spring)
    {
        SetListenerHeld(carry, false);
        if (carry->heldEntity)
        {
            carry->heldEntity->isHeld = 0;
            WorldMessage message{};
            WorldMessage_Init(&message, kMsgAvatarCarryActionLost);
            Send(carry->heldEntity, &message);
        }
        if (carry->beam)
        {
            GravityGunBeam_Stop(carry->beam);
            carry->beam = nullptr;
        }
        Common_util_82223698(physics->entity, 69, nullptr);
        Common_util_8238EAB0(&physics->world->physics, carry->spring);
        if (Entity* const object = carry->heldEntity)
        {
            object->hasNewTarget = 0;
            object->holdsTarget = 0;
            object->stopsActuator = 1;
        }
        hkpEntity_Activate(carry->heldBody);
        HavokReferencedObject_RemoveReference(carry->spring);
        carry->spring = nullptr;
        carry->heldEntity = nullptr;
        carry->heldBody = nullptr;
    }
    carry->letsGo = 0;
    ClearFlag(physics->body, kActorBodyFlagIsCarrying);
    physics->body->carrySpeedScale = 1.0f;
}
