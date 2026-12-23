#include "game/rope_ends.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <vector>

#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "core/thread_context.h"
#include "game/actuator.h"
#include "game/asset_handlers.h"
#include "game/avatar.h"
#include "game/avatar_net_object.h"
#include "game/collision_info.h"
#include "game/havok_constraints.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/player_camera.h"
#include "game/rope.h"
#include "game/rope_physics.h"
#include "game/vehicle_block.h"
#include "game/world_query.h"

namespace
{
constexpr int32_t kAttachEffect = 257;
constexpr int32_t kDetachEffect = 258;
constexpr int32_t kShapeMemoryClass = 39;
constexpr int32_t kPhantomMemoryClass = 49;
constexpr int32_t kNoRopeEnd = 2;
constexpr uint8_t kModelHoldValue = 1; // the model value set while a kind 2 end holds anything
constexpr uint32_t kMotionTypeKeyframed = 6;
constexpr uint32_t kMotionTypeFixed = 7;

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 Scale(const Vec4& v, float scale)
{
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

void Send(Entity* entity, WorldMessage* message)
{
    Entity_Class(entity)->handleMessage(reinterpret_cast<Object*>(entity), message);
}

bool IsLocal(const Entity* entity)
{
    return entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0;
}

HavokReferencedObject* AllocHavokObject(int32_t size, int32_t memoryClass)
{
    auto* const object =
        static_cast<HavokReferencedObject*>(hkThreadMemory_allocateChunk(t_havokThreadMemory, size, memoryClass));
    object->memSizeAndFlags = static_cast<uint16_t>(size);
    return object;
}

void DropConstraint(void* world, HavokReferencedObject* constraint)
{
    int32_t result;
    hkpWorld_RemoveConstraint(&result, world, constraint);
    HavokReferencedObject_RemoveReference(constraint);
}

void SetStrength(HavokReferencedObject* constraint, float strength)
{
    SetF32_1C(static_cast<HavokReferencedObject*>(HavokConstraint_Data(constraint)), strength);
}

// The point of the body's space in the world.
Vec4 BodyPoint(const void* body, const Vec4& point)
{
    const Vec4 turned = Quat_Rotate(HavokRigidBody_Rotation(body), Vec4{point.x, point.y, point.z, 0.0f});
    const Vec4 position = HavokEntity_Position(body);
    return Vec4{turned.x + position.x, turned.y + position.y, turned.z + position.z, turned.w + position.w};
}

Vec4 ToWorld(void* body, const Vec4& point)
{
    Matrix44 transform;
    Vec4 out;
    hkVector4_setTransformedPos(&out, Rope_util_8234AB60(&transform, body), &point);
    return out;
}

Vec4 ToBody(void* body, const Vec4& point)
{
    Matrix44 transform;
    Vec4 out;
    hkVector4_setTransformedInversePos(&out, Rope_util_8234AB60(&transform, body), &point);
    return out;
}

const HavokCdBody* Root(const HavokCdBody* body)
{
    while (const HavokCdBody* const parent = HavokCdBody_Parent(body))
        body = parent;
    return body;
}

void SendPair(int32_t type, Entity* receiver, RopeEnd* own, RopeEnd* other)
{
    WorldMessageMagnetPair message{};
    WorldMessage_Init(&message, type);
    message.ownEnd = own;
    message.otherEnd = other;
    Send(receiver, &message);
}

bool MayAttach(RopeEndKind1* own, RopeEndKind1* other)
{
    WorldMessageMagnetCheckAttach message{};
    WorldMessage_Init(&message, kObjMsgBanjoAvatarMagnetCheckAttach);
    message.ownEnd = own;
    message.otherEnd = other;
    message.mayAttach = 1;
    Send(own->owner, &message);
    return message.mayAttach != 0;
}

bool StillValid(Entity* entity)
{
    WorldMessageStillValid message{};
    WorldMessage_Init(&message, kObjMsgBanjoAvatarGrabIsConnectorAttachmentStillValid);
    message.isValid = 1;
    Send(entity, &message);
    return message.isValid != 0;
}

void SendToBoth(const RopeEndKind0* end, int32_t type)
{
    WorldMessageRopeEndEntity message{};
    WorldMessage_Init(&message, type);
    message.ropeEnd = const_cast<RopeEndKind0*>(end);
    message.otherEntity = end->attachedEntity;
    Send(end->rope, &message);

    WorldMessageRopeEndEntity otherMessage{};
    WorldMessage_Init(&otherMessage, type);
    otherMessage.ropeEnd = const_cast<RopeEndKind0*>(end);
    otherMessage.otherEntity = end->rope;
    Send(end->attachedEntity, &otherMessage);
}

// Every overlapping root, as hkpAllCdBodyPairCollector keeps them.
class AllOverlaps final : public HavokCdBodyPairCollector
{
public:
    void vf1(const HavokCdBody*, const HavokCdBody* other) override { roots.push_back(Root(other)); }

    std::vector<const HavokCdBody*> roots;
};

// 0x82A550F8 on the Xbox, shared with every other getter of the kind.
int32_t Kind0_IsAttached(RopeEnd* end)
{
    return static_cast<const RopeEndKind0*>(end)->isAttached;
}

// 0x82A695F8, likewise.
int32_t Kind1_IsAttached(RopeEnd* end)
{
    return static_cast<const RopeEndKind1*>(end)->isJoined;
}

// 0x82A695E0, likewise.
void Kind2_SetEntity(RopeEnd* end, Entity* entity)
{
    static_cast<RopeEndKind2*>(end)->owner = entity;
}

int32_t ReturnOne(RopeEnd*)
{
    return 1;
}

// Whether the phantom is this kind 1 end's; the Xbox shares 0x82544178 with R1_Audio_callback.
int32_t Kind1_IsPhantom(RopeEnd* end, const void* phantom)
{
    return phantom == static_cast<const RopeEndKind1*>(end)->phantom;
}

// Whether a kind 2 end holds the slot by a constraint of its own and not by the rope's chain.
bool HeldByConstraint(const RopeEndKind2* end, int32_t slot)
{
    return end->whichEnd == kNoRopeEnd || slot != 0 || end->holds[slot].usesConstraint != 0;
}

void ForceDetach(RopeEndKind2* end)
{
    if (end->model)
        Common_util_822E8258(&end->model->objectValues, kModelHoldValue, 0);
    WorldMessageRopeCount message{};
    WorldMessage_Init(&message, kObjMsgBanjoAvatarStickyBallForceDetach);
    message.rope = end->rope;
    message.endOrHoldCount = end->whichEnd;
    Send(end->owner, &message);
}

// Checks a held thing is still valid and near enough, and gives its owner the pull as a contact; false to let go.
bool UpdateHold(RopeEndKind2* end, int32_t slot)
{
    constexpr float kMaxDistance = 2.0f;
    constexpr float kMaxDistanceConstrained = 10.0f;
    constexpr float kMinContactSquared = 0.001f;
    constexpr float kImpulseScale = -0.002f; // flt_8210A2D8
    constexpr float kHardImpulse = 10.0f;
    constexpr int32_t kNoContact = -2;
    constexpr uint32_t kContactFlags = 2;

    RopeEndHold& hold = end->holds[slot];
    if (!end->sticks)
        return false;
    if (!hold.isJoined)
        Rope_shared_82545860(end, slot);
    if (!StillValid(hold.entity))
        return false;

    const Vec4 own = ToWorld(end->body, hold.ownPivot);
    const Vec4 held = ToWorld(hold.body, hold.pivot);
    const Vec4 offset = Sub(own, held);
    const auto* const rope = static_cast<const Rope*>(end->rope);
    const bool constrained = (end->whichEnd ? rope->endConstraint : rope->startConstraint) != nullptr;
    const float limit = constrained ? kMaxDistanceConstrained : kMaxDistance;
    const float squared = Dot3(offset, offset);
    if (squared > limit * limit)
        return false;
    if (!hold.constraint || squared <= kMinContactSquared)
        return true;

    const Vec4 normal = Scale(offset, -1.0f / std::sqrt(squared));
    Vec4 impulse{};
    if (const float* const solved = HavokConstraint_Results(hold.constraint))
        impulse = Scale(Vec4{solved[0], solved[2], solved[4], 0.0f}, kImpulseScale);
    void* part = nullptr;
    const bool hard = std::sqrt(Dot3(impulse, impulse)) > kHardImpulse;
    Common_util_823A89A0(hold.entity, hold.body, end->rope, nullptr, &own, &normal, &impulse, hold.shapeKey, kNoContact,
                         kContactFlags, hard ? &part : nullptr);
    return true;
}

// Pulls the end's body toward the heaviest moving body its phantom overlaps.
void PullToHeaviest(RopeEndKind2* end, const Vec4& position)
{
    constexpr int32_t kMaxBodies = 10;
    struct Candidate
    {
        void* body;
        Vec4 position; // summed over the overlaps, and not divided again on the Xbox either
        float mass;
    };
    Candidate candidates[kMaxBodies];
    int32_t count = 0;

    const int32_t overlaps = HavokPhantom_OverlapCount(end->phantom);
    for (int32_t i = 0; i < overlaps; ++i)
    {
        void* const body = HavokCollidable_Entity(Root(HavokPhantom_OverlapCollidable(end->phantom, i)));
        if (!body)
            continue;
        const void* const owner = HavokEntity_UserData(body);
        if (!owner || owner == end->rope || owner == end->owner)
            continue;
        const uint8_t motion = HavokEntity_MotionType(body);
        if (motion == kMotionTypeFixed || motion == kMotionTypeKeyframed)
            continue;

        const Vec4 bodyPosition = HavokEntity_Position(body);
        Candidate* const known =
            std::find_if(candidates, candidates + count, [body](const Candidate& c) { return c.body == body; });
        if (known != candidates + count)
        {
            known->position =
                Vec4{known->position.x + bodyPosition.x, known->position.y + bodyPosition.y,
                     known->position.z + bodyPosition.z, known->position.w + bodyPosition.w};
        }
        else if (count < kMaxBodies)
        {
            candidates[count++] = Candidate{body, bodyPosition, hkpRigidBody_getMass(HavokEntity_Motion(body))};
        }
    }

    const Candidate* heaviest = nullptr;
    float mass = 0.0f;
    for (int32_t i = 0; i < count; ++i)
    {
        if (candidates[i].mass > mass)
        {
            mass = candidates[i].mass;
            heaviest = &candidates[i];
        }
    }
    if (!heaviest) // the Xbox reads the entry before the first
        return;

    const Vec4 offset = Sub(heaviest->position, position);
    const float squared = Dot3(offset, offset);
    const Vec4 force = Scale(offset, 1.0f / std::sqrt(squared) * (end->pull / squared));
    Common_util_82256130(end->body, end->rope->frameTime, &force);
}
} // namespace

RopeEnd* Rope_CreateEndKind0()
{
    auto* const end = static_cast<RopeEndKind0*>(Mem_AllocZeroed(sizeof(RopeEndKind0)));
    end->destroy = Rope_GetClass_callback_82543738;
    end->isHolding = Kind0_IsAttached;
    end->holdsEntity = Rope_GetClass_callback_82543948;
    end->letGo = Rope_GetClass_callback_helper_82543970;
    end->attach = Rope_GetClass_callback_82543770;
    end->addToWorld = Rope_GetClass_callback_82543938;
    return end;
}

// 0x82543738
void Rope_GetClass_callback_82543738(RopeEnd* end)
{
    Rope_GetClass_callback_helper_82543970(end);
    Mem_Free(end);
}

// 0x82543770. Joins the two bodies by the rope's chain or a constraint, then tells both entities.
int32_t Rope_GetClass_callback_82543770(RopeEnd* end, const RopeAttachBlock* block)
{
    constexpr uint32_t kLayerMask = 0x3F;
    auto* const self = static_cast<RopeEndKind0*>(end);
    self->attachedEntity = block->entity;
    void* const bodyA = block->ropeBody ? block->ropeBody : block->rope->rigidBody;
    void* const bodyB = block->body ? block->body : block->entity->rigidBody;
    self->usesChain = block->usesChain;
    if (block->usesChain)
    {
        Rope_AttachBodyToEnd(static_cast<Rope*>(self->rope), self->whichEnd, block->body, &block->ropePivot,
                             &block->pivot);
    }
    else
    {
        if (block->usesRagdoll)
        {
            self->constraint = Constraint_CreateRagdoll(bodyA, bodyB, block->ropePivot, block->pivot, block->ropeTwist,
                                                   block->twist, block->ropePlane, block->plane, -block->coneLimit,
                                                   block->coneLimit, -block->planeLimit, block->planeLimit, -block->twistLimit,
                                                   block->twistLimit, block->tau, block->maxFrictionTorque);
        }
        else
        {
            self->constraint = Constraint_CreateBallAndSocket(bodyA, bodyB, block->ropePivot, block->pivot);
        }
        HavokConstraint_SetWantsRuntime(self->constraint, 1);
        hkpWorld_AddConstraint(t_threadContext.world, self->constraint);
    }
    self->isAttached = 1;
    if (block->copiesLayer)
        HavokEntity_SetFilterInfo(bodyB, HavokEntity_FilterInfo(bodyA) & kLayerMask);
    SendToBoth(self, kObjMsgBanjoAvatarAttached);
    return 1;
}

// 0x82543938
void Rope_GetClass_callback_82543938(RopeEnd* end, Entity* rope, Entity*, VehicleBlock*, void*, ModelInstance*,
                                     const Vec4*, int32_t which)
{
    auto* const self = static_cast<RopeEndKind0*>(end);
    self->whichEnd = which;
    self->rope = rope;
}

// 0x82543948
int32_t Rope_GetClass_callback_82543948(RopeEnd* end, const Entity* entity)
{
    const auto* const self = static_cast<const RopeEndKind0*>(end);
    return entity == self->rope || entity == self->attachedEntity;
}

// 0x82543970
void Rope_GetClass_callback_helper_82543970(RopeEnd* end)
{
    auto* const self = static_cast<RopeEndKind0*>(end);
    if (!self->isAttached)
        return;
    if (self->usesChain)
        Rope_DetachBodyFromEnd(static_cast<Rope*>(self->rope), self->whichEnd);
    else
        DropConstraint(t_threadContext.world, self->constraint);
    SendToBoth(self, kObjMsgBanjoAvatarDetached);
    self->constraint = nullptr;
    self->attachedEntity = nullptr;
    self->isAttached = 0;
}

// 0x82543A78
RopeEnd* Rope_util_82543A78(float length, float radius)
{
    constexpr int32_t kCapsuleSize = 0x40;
    constexpr int32_t kPhantomSize = 0x160;
    constexpr uint32_t kPhantomFilter = 0x12;

    auto* const end = static_cast<RopeEndKind1*>(Mem_AllocZeroed(sizeof(RopeEndKind1)));
    end->destroy = Rope_util_callback;
    end->isHolding = Kind1_IsAttached;
    end->holdsEntity = Rope_util_callback_82544190;
    end->letGo = vehicleBlockTowbar_Detach;
    end->addToWorld = vehicleBlockTowbar_InitClass_callback_helper_82544098;
    end->removeFromWorld = vehicleBlockTowbar_util_82544100;
    end->setEnabled = Rope_util_callback_82544160;
    end->setEntity = Set32_5C;
    end->ownsPhantom = Kind1_IsPhantom;
    end->step = vehicleBlockTowbar_InitClass_callback_helper;
    end->lateStep = vehicleBlockTowbar_InitClass_callback_helper_82543D30;

    HavokReferencedObject* const shape =
        hkpCapsuleShape_ctor(AllocHavokObject(kCapsuleSize, kShapeMemoryClass), Vec4{length, 0.0f, 0.0f, 0.0f},
                             Vec4{0.0f, 0.0f, 0.0f, 0.0f}, radius);
    const Matrix44 transform{
        {{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}}};
    end->phantom = hkpSimpleShapePhantom_ctor(AllocHavokObject(kPhantomSize, kPhantomMemoryClass), shape, &transform,
                                            kPhantomFilter);
    HavokReferencedObject_RemoveReference(shape);
    end->acceptsOthers = 1;
    end->seeksOthers = 1;
    return end;
}

// 0x82543C78
void Rope_util_callback(RopeEnd* end)
{
    auto* const self = static_cast<RopeEndKind1*>(end);
    vehicleBlockTowbar_util_82544100(self);
    hkReferencedObject_removeReference(self->phantom);
    Mem_Free(self);
}

// 0x82543CB8. The strength rises to 1, slowly for the first second.
void vehicleBlockTowbar_InitClass_callback_helper(RopeEnd* end, float deltaTime)
{
    constexpr float kSlowRise = 0.021f;      // flt_8210031C
    constexpr float kSlowRiseScale = 0.1f;   // flt_820FF3BC
    constexpr float kRise = 0.038f;          // flt_82100320
    auto* const self = static_cast<RopeEndKind1*>(end);
    if (!self->partner || self->strength >= 1.0f)
        return;
    self->joinedTime += self->owner->frameTime;
    if (self->joinedTime < 1.0f)
        self->strength += deltaTime * kSlowRise * kSlowRiseScale;
    else
        self->strength += deltaTime * kRise;
    if (self->strength > 1.0f)
        self->strength = 1.0f;
}

// 0x82543D30. Moves its phantom there, then checks the one it's joined with still holds or joins the nearest free one
// facing it.
void vehicleBlockTowbar_InitClass_callback_helper_82543D30(RopeEnd* end, const Vec4* position, const Vec4* rotation)
{
    constexpr float kBestDot = 0.5f;
    constexpr float kDotSlack = 0.1f;
    auto* const self = static_cast<RopeEndKind1*>(end);
    if (!self->phantom)
        return;

    Matrix44 transform;
    hkRotation_setFromQuaternion(&transform, rotation);
    transform.r[3] = *position;
    Common_util_829784F8(self->phantom, &transform);

    if (self->isJoined)
    {
        if (!self->constraint)
            return;
        SetStrength(self->constraint, self->strength);
        if (!StillValid(self->partner->owner))
            vehicleBlockTowbar_Detach(self);
        return;
    }
    if (!self->seeksOthers || !HavokPhantom_World(self->phantom))
        return;

    AllOverlaps overlaps;
    HavokPhantom_Vf15(self->phantom, &overlaps, nullptr);
    const Vec4 axis = Quat_Rotate(*rotation, Vec4{1.0f, 0.0f, 0.0f, 0.0f});
    RopeEndKind1* best = nullptr;
    float bestDot = kBestDot;
    float bestDistance = FLT_MAX;
    for (const HavokCdBody* const root : overlaps.roots)
    {
        void* const phantom = HavokCollidable_Phantom(root);
        if (!phantom)
            break;
        WorldMessageFindMagnet message{};
        WorldMessage_Init(&message, kObjMsgBanjoAvatarFindMagnet);
        message.phantom = phantom;
        Send(static_cast<Entity*>(HavokEntity_UserData(phantom)), &message);
        auto* const magnet = static_cast<RopeEndKind1*>(message.ropeEnd);
        if (!magnet)
            break;
        if (magnet->isJoined || !magnet->acceptsOthers || (self->makesConstraint && magnet->owner == self->owner))
            continue;
        const float dot = Dot3(axis, message.direction);
        if (dot >= bestDot + kDotSlack)
            continue;
        const Vec4 offset = Sub(*position, message.position);
        const float distance = Dot3(offset, offset);
        if (distance < bestDistance)
        {
            best = magnet;
            bestDot = dot;
            bestDistance = distance;
        }
    }
    if (best)
        vehicleBlockTowbar_Attach(self, best);
}

// 0x82544098
void vehicleBlockTowbar_InitClass_callback_helper_82544098(RopeEnd* end, Entity* rope, Entity* other,
                                                           VehicleBlock* block, void* body, ModelInstance*,
                                                           const Vec4* pivot, int32_t)
{
    auto* const self = static_cast<RopeEndKind1*>(end);
    self->owner = rope;
    self->otherOwner = other;
    self->block = block;
    self->body = body;
    self->pivot = *pivot;
    hkpWorld_AddPhantom(t_threadContext.world, self->phantom);
    HavokWorldObject_SetUserData(self->phantom, self->owner);
}

// 0x82544100
void vehicleBlockTowbar_util_82544100(RopeEnd* end)
{
    auto* const self = static_cast<RopeEndKind1*>(end);
    vehicleBlockTowbar_Detach(self);
    if (!self->phantom)
        return;
    HavokWorldObject_SetUserData(self->phantom, nullptr);
    if (void* const world = HavokPhantom_World(self->phantom))
        hkpWorld_RemovePhantom(world, self->phantom);
}

// 0x82544160
void Rope_util_callback_82544160(RopeEnd* end, int32_t isEnabled, int32_t)
{
    auto* const self = static_cast<RopeEndKind1*>(end);
    self->seeksOthers = isEnabled;
    self->acceptsOthers = isEnabled;
}

// 0x82544170
void Set32_5C(RopeEnd* end, Entity* entity)
{
    static_cast<RopeEndKind1*>(end)->otherOwner = entity;
}

// 0x82544190
int32_t Rope_util_callback_82544190(RopeEnd* end, const Entity* entity)
{
    const auto* const self = static_cast<const RopeEndKind1*>(end);
    return self->isJoined && self->partner->owner == entity;
}

// 0x825441B8. Parts the two; both entities are told when a constraint held them.
void vehicleBlockTowbar_Detach(RopeEnd* end)
{
    auto* const self = static_cast<RopeEndKind1*>(end);
    if (!self->isJoined)
        return;
    RopeEndKind1* const other = self->partner;
    if (self->constraint)
    {
        DropConstraint(HavokPhantom_World(self->phantom), self->constraint);
        SendPair(kObjMsgBanjoAvatarMagnetDetach, self->owner, self, other);
        SendPair(kObjMsgBanjoAvatarMagnetDetach, other->owner, other, self);
        const Vec4 point = BodyPoint(self->body, self->pivot);
        Common_util_823A5580(self->owner, kDetachEffect, &point);
    }
    for (RopeEndKind1* const side : {other, self})
    {
        side->constraint = nullptr;
        side->partner = nullptr;
        side->isJoined = 0;
        side->unk70 = 0;
    }
}

// 0x82544380. Joins the two unless either entity objects; the constraint starts without strength.
int32_t vehicleBlockTowbar_Attach(RopeEndKind1* end, RopeEndKind1* other)
{
    if (!MayAttach(end, other) || !MayAttach(other, end))
        return 0;
    if (end->makesConstraint)
    {
        SendPair(kObjMsgBanjoAvatarMagnetAttach, end->owner, end, other);
        SendPair(kObjMsgBanjoAvatarMagnetAttach, other->owner, other, end);
        const Vec4 point = BodyPoint(end->body, end->pivot);
        Common_util_823A5580(end->owner, kAttachEffect, &point);
    }
    end->partner = other;
    end->isJoined = 1;
    other->partner = end;
    other->isJoined = 1;
    end->strength = 0.0f;
    end->partnerBody = other->body;
    other->strength = 0.0f;
    if (end->makesConstraint)
    {
        end->constraint = Constraint_CreateMalleableBallAndSocket(end->body, other->body, end->pivot, other->pivot);
        SetStrength(end->constraint, end->strength);
        hkpWorld_AddConstraint(t_threadContext.world, end->constraint);
        other->constraint = end->constraint;
    }
    other->joinedTime = 0.0f;
    end->joinedTime = 0.0f;
    return 1;
}

// 0x825445B0
RopeEnd* Rope_GetClass_callback_helper_825445B0(const AssetId* stickCue, const AssetId* letGoCue, float size,
                                                float pull)
{
    constexpr int32_t kPhantomSize = sizeof(HavokAabbPhantom); // 0xD0 on the Xbox
    constexpr uint32_t kPhantomFilter = 0x1B;

    auto* const end = static_cast<RopeEndKind2*>(Mem_AllocZeroed(sizeof(RopeEndKind2)));
    end->destroy = Rope_GetClass_callback_callback;
    end->isHolding = Rope_GetClass_callback_callback_82545298;
    end->holdsEntity = Rope_GetClass_callback_callback_825452B0;
    end->letGo = Rope_GetClass_callback_callback_helper_825452F0;
    end->onBodyRemoved = Rope_GetClass_callback_callback_82545340;
    end->addToWorld = Rope_GetClass_callback_callback_82544798;
    end->removeFromWorld = Rope_GetClass_callback_callback_helper;
    end->setEnabled = Rope_GetClass_callback_callback_82545288;
    end->setEntity = Kind2_SetEntity;
    end->step = Rope_GetClass_callback_callback_82544888;
    end->lateStep = Rope_GetClass_callback_callback_82544B08;
    end->marksBody = ReturnOne;
    end->onPartsBrokeOff = Rope_GetClass_callback_callback_82545388;
    end->getHeldBox = Rope_GetClass_callback_callback_825454B0;
    end->getHeldMass = Rope_GetClass_callback_callback_82545590;

    end->sticks = 1;
    end->stickCue = *stickCue;
    end->letGoCue = *letGoCue;
    end->phantomHalfSize = size;
    end->pull = pull;
    const Vec4 box[2] = {{-size, -size, -size, 0.0f}, {size, size, size, 0.0f}};
    end->phantom = hkpAabbPhantom_ctor(AllocHavokObject(kPhantomSize, kPhantomMemoryClass), box, kPhantomFilter);
    return end;
}

// 0x82544758
void Rope_GetClass_callback_callback(RopeEnd* end)
{
    auto* const self = static_cast<RopeEndKind2*>(end);
    Rope_GetClass_callback_callback_helper(self);
    hkReferencedObject_removeReference(self->phantom);
    Mem_Free(self);
}

// 0x82544798
void Rope_GetClass_callback_callback_82544798(RopeEnd* end, Entity* rope, Entity* other, VehicleBlock*,
                                              void* body, ModelInstance* model, const Vec4*, int32_t which)
{
    auto* const self = static_cast<RopeEndKind2*>(end);
    self->rope = rope;
    self->model = model;
    self->whichEnd = which;
    self->owner = other;
    self->body = body;
    rope->collisionFlags |= 0x20 | 0x40 | 0x100;
    hkpWorld_AddPhantom(t_threadContext.world, self->phantom);
    HavokWorldObject_SetUserData(self->phantom, self->rope);
}

// 0x82544828
void Rope_GetClass_callback_callback_helper(RopeEnd* end)
{
    auto* const self = static_cast<RopeEndKind2*>(end);
    if (self->phantom)
    {
        HavokWorldObject_SetUserData(self->phantom, nullptr);
        if (void* const world = HavokPhantom_World(self->phantom))
            hkpWorld_RemovePhantom(world, self->phantom);
    }
    Rope_GetClass_callback_callback_helper_825452F0(self);
}

// 0x82544888. Takes hold of what its body touched, then has the net objects it holds follow its player.
void Rope_GetClass_callback_callback_82544888(RopeEnd* end, float)
{
    constexpr float kOwnPivotScale = 1.2f;     // flt_8210389C
    constexpr uint32_t kContactFlag1 = 0x1;
    constexpr uint32_t kContactFlag100 = 0x100;
    constexpr uint32_t kContactFlag80000 = 0x80000;

    auto* const self = static_cast<RopeEndKind2*>(end);
    if (self->owner && !IsLocal(self->owner))
        return;
    if (self->sticks)
    {
        const InlineArray& contacts = self->rope->collisionInfo.contacts;
        const auto* const last = InlineArray_End<CollisionContact>(contacts);
        for (const auto* contact = InlineArray_Begin<CollisionContact>(contacts); contact < last; ++contact)
        {
            if (!contact->otherBody || contact->body != self->body)
                continue;
            auto* const other = static_cast<Entity*>(contact->otherEntity);
            if (Rope_GetClass_callback_callback_825452B0(self, other) || other == self->rope)
                continue;
            if (other != self->owner)
            {
                WorldMessageStickyBallCheckAttach message{};
                WorldMessage_Init(&message, kObjMsgBanjoAvatarStickyBallCheckAttach);
                message.ropeEnd = self;
                message.body = contact->otherBody;
                message.owner = self->owner;
                message.mayStick = (!(contact->flags & kContactFlag1) || (contact->flags & kContactFlag100)) &&
                                !(contact->flags & kContactFlag80000);
                Send(other, &message);
                if (message.mayStick)
                {
                    Rope_shared_82545610(self, -1, other, contact->otherBody, contact->otherPart, contact->otherShapeKey, true,
                                         contact->flags & kContactFlag1, contact->point, contact->otherLocalPoint,
                                         Scale(contact->localPoint, kOwnPivotScale));
                }
            }
            WorldMessage message{};
            WorldMessage_Init(&message, kObjMsgBanjoAvatarStickyBallContact);
            Send(self->rope, &message);
        }
    }

    if (!g_isOnline || !self->owner)
        return;
    WorldMessageControllingPlayer message{};
    WorldMessage_Init(&message, kObjMsgAvatarMultiPlayerGetControllingPlayerID);
    Send(self->owner, &message);
    if (!message.wasAnswered)
        return;
    for (const RopeEndHold& hold : self->holds)
    {
        if (!hold.isUsed)
            continue;
        MultiplayerObject* const object = hold.entity->netObject;
        if (object && NetObj_IsLocal(object))
            NetObj_Vf24(object, message.player);
    }
}

// 0x82544B08. Moves its phantom there, checks each thing it holds, and is pulled to a body near while it holds none.
void Rope_GetClass_callback_callback_82544B08(RopeEnd* end, const Vec4* position, const Vec4*)
{
    auto* const self = static_cast<RopeEndKind2*>(end);
    const float size = self->phantomHalfSize;
    const Vec4 box[2] = {{position->x - size, position->y - size, position->z - size, position->w},
                         {position->x + size, position->y + size, position->z + size, position->w}};
    hkpAabbPhantom_SetAabb(static_cast<HavokAabbPhantom*>(self->phantom), box);

    for (int32_t slot = 0; slot < RopeEndKind2::kHolds; ++slot)
    {
        if (self->holds[slot].lostBody)
            Rope_GetClass_callback_callback_helper_82545B80(self, slot);
    }
    if (self->lastHoldCount > 0 && !self->holdCount)
        ForceDetach(self);

    for (int32_t slot = 0; slot < RopeEndKind2::kHolds; ++slot)
    {
        if (self->holds[slot].isUsed && !UpdateHold(self, slot))
        {
            Rope_shared_82545988(self, slot);
            if (!self->holdCount && self->sticks)
                ForceDetach(self);
        }
        self->holds[slot].lostBody = 0;
    }

    if (!self->holdCount && self->pulls)
        PullToHeaviest(self, *position);
    self->lastHoldCount = self->holdCount;
}

// 0x82545288
void Rope_GetClass_callback_callback_82545288(RopeEnd* end, int32_t sticks, int32_t pulls)
{
    auto* const self = static_cast<RopeEndKind2*>(end);
    self->sticks = sticks;
    self->pulls = pulls;
}

// 0x82545298
int32_t Rope_GetClass_callback_callback_82545298(RopeEnd* end)
{
    return static_cast<const RopeEndKind2*>(end)->holdCount > 0;
}

// 0x825452B0
int32_t Rope_GetClass_callback_callback_825452B0(RopeEnd* end, const Entity* entity)
{
    for (const RopeEndHold& hold : static_cast<const RopeEndKind2*>(end)->holds)
    {
        if (hold.isUsed && hold.entity == entity)
            return 1;
    }
    return 0;
}

// 0x825452F0
void Rope_GetClass_callback_callback_helper_825452F0(RopeEnd* end)
{
    for (int32_t slot = 0; slot < RopeEndKind2::kHolds; ++slot)
        Rope_shared_82545988(static_cast<RopeEndKind2*>(end), slot);
}

// 0x82545340. Has the entity looked for again at the next step.
void Rope_GetClass_callback_callback_82545340(RopeEnd* end, const Entity* entity)
{
    for (RopeEndHold& hold : static_cast<RopeEndKind2*>(end)->holds)
    {
        if (hold.isUsed && hold.entity == entity)
        {
            hold.lostBody = 1;
            return;
        }
    }
}

// 0x82545388. Holds on to the parts that broke off in place of the bodies they were part of.
void Rope_GetClass_callback_callback_82545388(RopeEnd* end, const BrokenOffPart* first,
                                              const BrokenOffPart* last)
{
    auto* const self = static_cast<RopeEndKind2*>(end);
    for (int32_t slot = 0; slot < RopeEndKind2::kHolds; ++slot)
    {
        const RopeEndHold& hold = self->holds[slot];
        if (!hold.isUsed)
            continue;
        for (const BrokenOffPart* part = first; part < last; ++part)
        {
            if (part->body != hold.body || part->shapeKey != hold.shapeKey)
                continue;
            Entity* const entity = hold.entity;
            const Vec4 point = hold.touchPoint;
            const Vec4 ownPivot = ToBody(self->body, point);
            const Vec4 heldPivot = ToBody(hold.body, point);
            Rope_shared_82545988(self, slot);
            Rope_shared_82545610(self, slot, entity, part->partBody, 0, -1, false, 0, point, heldPivot, ownPivot);
        }
    }
}

// 0x825454B0
int32_t Rope_GetClass_callback_callback_825454B0(RopeEnd* end, Vec4* min, Vec4* max)
{
    const auto* const self = static_cast<const RopeEndKind2*>(end);
    if (!self->holdCount)
        return 0;
    *min = Vec4{FLT_MAX, FLT_MAX, FLT_MAX, 0.0f};
    *max = Vec4{-FLT_MAX, -FLT_MAX, -FLT_MAX, 0.0f};
    for (const RopeEndHold& hold : self->holds)
    {
        if (!hold.isUsed)
            continue;
        Vec4 holdMin;
        Vec4 holdMax;
        Common_util_82216F80(hold.body, &holdMin, &holdMax);
        *min = Vec4{std::min(min->x, holdMin.x), std::min(min->y, holdMin.y), std::min(min->z, holdMin.z),
                    std::min(min->w, holdMin.w)};
        *max = Vec4{std::max(max->x, holdMax.x), std::max(max->y, holdMax.y), std::max(max->z, holdMax.z),
                    std::max(max->w, holdMax.w)};
    }
    return 1;
}

// 0x82545590
float Rope_GetClass_callback_callback_82545590(RopeEnd* end)
{
    float mass = 0.0f;
    for (const RopeEndHold& hold : static_cast<const RopeEndKind2*>(end)->holds)
    {
        if (hold.isUsed && !hold.usesConstraint)
            mass += hkpRigidBody_getMass(HavokEntity_Motion(hold.body));
    }
    return mass;
}

// 0x82545610
int32_t Rope_shared_82545610(RopeEndKind2* end, int32_t slot, Entity* entity, void* body, uint32_t object, int32_t key,
                             bool joinLater, int32_t usesConstraint, const Vec4& point, const Vec4& heldPivot,
                             const Vec4& ownPivot)
{
    constexpr float kAskPeriod = 2.0f;
    int32_t index = slot;
    if (slot < 0)
    {
        index = 0;
        while (index < RopeEndKind2::kHolds && end->holds[index].isUsed)
            ++index;
        if (end->holdCount >= RopeEndKind2::kHolds || index == RopeEndKind2::kHolds)
            return 0;
    }

    const float now = Time_SinceStartup();
    if (end->lastAskTime == 0.0f || now - end->lastAskTime > kAskPeriod)
    {
        if (entity->netObject)
            Common_util_8267F188(entity->netObject);
        end->lastAskTime = Time_SinceStartup();
    }
    if (!IsLocal(entity))
        return 0;

    RopeEndHold& hold = end->holds[index];
    Common_util_823A5580(end->rope, kAttachEffect, &point);
    hold.entity = entity;
    hold.body = body;
    hold.shapeKey = key;
    hold.object = object;
    hold.usesConstraint = usesConstraint;
    hold.isUsed = 1;
    hold.ownPivot = ownPivot;
    hold.lostBody = 0;
    hold.pivot = heldPivot;
    hold.isJoined = 0;
    hold.touchPoint = point;
    ++end->holdCount;

    WorldMessageStickyBallAttach message{};
    WorldMessage_Init(&message, kObjMsgBanjoAvatarStickyBallAttach);
    message.owner = end->owner;
    Send(hold.entity, &message);
    if (end->owner && end->rope)
    {
        WorldMessageRopeCount connection{};
        WorldMessage_Init(&connection, kObjMsgBanjoAvatarStickyBallConnection);
        connection.rope = end->rope;
        connection.endOrHoldCount = end->holdCount;
        Send(end->owner, &connection);
    }
    ++hold.entity->ropeCount;
    World_PlayCue(hold.entity->world, &end->stickCue, &point, nullptr, 1.0f);
    if (!joinLater)
        Rope_shared_82545860(end, index);
    return 1;
}

// 0x82545860
void Rope_shared_82545860(RopeEndKind2* end, int32_t slot)
{
    RopeEndHold& hold = end->holds[slot];
    WorldMessageFindChildOffset message{};
    WorldMessage_Init(&message, kObjMsgBanjoAvatarGrabFindChildOffset);
    message.point = hold.pivot;
    Send(hold.entity, &message);
    hold.objectPivot = message.offset;

    if (HeldByConstraint(end, slot))
    {
        hold.constraint = Constraint_CreateBallAndSocket(end->body, hold.body, hold.ownPivot, hold.pivot);
        HavokConstraint_SetWantsRuntime(hold.constraint, 1);
        hkpWorld_AddConstraint(t_threadContext.world, hold.constraint);
    }
    else
    {
        Rope_AttachBodyToEnd(static_cast<Rope*>(end->rope), end->whichEnd, hold.body, &hold.ownPivot, &hold.pivot);
    }
    if (end->model)
        Common_util_822E8258(&end->model->objectValues, kModelHoldValue, 1);
    hold.savedLinearDamping = HavokRigidBody_LinearDamping(hold.body);
    hold.savedAngularDamping = HavokRigidBody_AngularDamping(hold.body);
    HavokRigidBody_SetDamping(hold.body, 1.0f, 1.0f);
    hold.isJoined = 1;
}

// 0x82545988
void Rope_shared_82545988(RopeEndKind2* end, int32_t slot)
{
    RopeEndHold& hold = end->holds[slot];
    if (!hold.isUsed)
        return;
    HavokRigidBody_SetDamping(hold.body, hold.savedLinearDamping, hold.savedAngularDamping);
    --hold.entity->ropeCount;
    WorldMessage message{};
    WorldMessage_Init(&message, kObjMsgBanjoAvatarStickyBallDetach);
    Send(hold.entity, &message);
    if (hold.isJoined)
    {
        if (HeldByConstraint(end, slot))
            DropConstraint(t_threadContext.world, hold.constraint);
        else
            Rope_DetachBodyFromEnd(static_cast<Rope*>(end->rope), end->whichEnd);
    }
    const Vec4 point = BodyPoint(end->body, hold.ownPivot);
    Common_util_823A5580(end->rope, kDetachEffect, &point);
    World_PlayCue(hold.entity->world, &end->letGoCue, &point, nullptr, 1.0f);
    hold.constraint = nullptr;
    hold.entity = nullptr;
    hold.isUsed = 0;
    hold.shapeKey = -1;
    --end->holdCount;
}

// 0x82545B80. Finds the object it held again, wherever that is now, and takes hold of the body it's part of.
void Rope_GetClass_callback_callback_helper_82545B80(RopeEndKind2* end, int32_t slot)
{
    const RopeEndHold& hold = end->holds[slot];
    if (!hold.object)
        return;
    WorldMessageFindParentFromChildOffset message{};
    WorldMessage_Init(&message, kObjMsgBanjoGeneralFindParentFromChildOffset);
    message.offset = hold.objectPivot;
    Send(reinterpret_cast<Entity*>(Caff_Pointer(hold.object)), &message);

    Entity* const parent = message.parent;
    void* const body = parent->rigidBody;
    if (!body)
        return;
    const uint32_t key = Rope_GetClass_callback_callback_helper_823A95E8(body, hold.object);
    if (key == UINT32_MAX)
        return;
    const Vec4 turned = Vec3_TransformNormal(message.point, parent->transform);
    const Vec4& origin = parent->transform.r[3];
    const Vec4 point{turned.x + origin.x, turned.y + origin.y, turned.z + origin.z, turned.w + origin.w};
    const Vec4 ownPivot = ToBody(end->body, point);
    const Vec4 heldPivot = ToBody(body, point);
    Rope_shared_82545610(end, slot, parent, body, hold.object, static_cast<int32_t>(key), false, 0, point, heldPivot,
                         ownPivot);
}
