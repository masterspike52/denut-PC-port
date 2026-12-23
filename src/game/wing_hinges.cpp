#include "game/wing_hinges.h"

#include <algorithm>
#include <cstdint>

#include "core/thread_context.h"
#include "game/entity_math.h"
#include "game/havok_constraints.h"
#include "game/vehicle_block_math.h"

using namespace BlockMath;

namespace
{
constexpr int32_t kLastHinge = 2;
constexpr float kSlack = 0.1f; // how far past its angles a hinge may go

HavokReferencedObject* AllocHavokObject(int32_t size, int32_t memoryClass)
{
    auto* const object =
        static_cast<HavokReferencedObject*>(hkThreadMemory_allocateChunk(t_havokThreadMemory, size, memoryClass));
    object->memSizeAndFlags = static_cast<uint16_t>(size);
    return object;
}

const HavokCdBody* Root(const HavokCdBody* body)
{
    while (const HavokCdBody* const parent = HavokCdBody_Parent(body))
        body = parent;
    return body;
}

// Turns the hinge's motor on, aimed at the angle.
void AimHinge(HavokReferencedObject* hinge, float angle)
{
    void* const data = HavokConstraint_Data(hinge);
    vehicleBlockWing_util_8296E678(data, hinge, true);
    HavokLimitedHinge_SetTargetAngle(data, angle);
}

// How far the outer hinges turn to fold a part back along the one before.
float FoldedBack(const WingHinges* hinges)
{
    return -(hinges->params.unfoldedAngle * 2.0f);
}
} // namespace

// 0x8254ADA0
void WingContactListener::vf0(HavokContactPointAddedEvent* event)
{
    const bool isA = event->callbackBody == HavokCollidable_Entity(Root(event->bodyA));
    void* const other = HavokCollidable_Entity(Root(isA ? event->bodyB : event->bodyA));
    if (other)
    {
        bool taken = HavokEntity_UserData(other) != vehicle;
        if (taken)
        {
            Vec4 point;
            hkVector4_setTransformedPos(&point, &toRoot, &event->contactPoint->position);
            taken = !(point.x > foldMargin || point.z < -foldMargin || point.z > foldLength + foldMargin);
        }
        if (!taken)
        {
            event->isRejected = 1;
            return;
        }
    }
    if (!event->type && !isTouching)
    {
        pendingBody = other;
        pendingPoint = event->contactPoint->position;
    }
}

// 0x8254AF00
void WingContactListener::vf1(void* confirmed)
{
    const auto* const event = static_cast<const HavokContactPointConfirmedEvent*>(confirmed);
    if (isTouching || !(event->separatingSpeed < -minContactSpeed))
        return;
    const HavokCdBody* const other =
        event->callbackBody == HavokCollidable_Entity(event->bodyA) ? event->bodyB : event->bodyA;
    if (event->type)
    {
        touchedBody = HavokCollidable_Entity(other);
        touchPoint = event->contactPoint->position;
        isTouching = 1;
    }
    else if (pendingBody)
    {
        touchedBody = pendingBody;
        touchPoint = pendingPoint;
        isTouching = 1;
    }
}

// 0x8222A140
void WingContactListener::vf3(void* processed)
{
    const auto* const event = static_cast<const HavokContactProcessEvent*>(processed);
    if (event->contacts->pointsEnd - event->contacts->points <= 0)
        return;
    const HavokCdBody* const other =
        event->callbackBody == HavokCollidable_Entity(event->collidableA) ? event->collidableB : event->collidableA;
    touchedBody = HavokCollidable_Entity(other);
    isTouching = 1;
    touchPoint = event->contacts->points[0].contactPoint.position;
}

void WingContactListener::Forget()
{
    touchedBody = nullptr;
    isTouching = 0;
    pendingBody = nullptr;
    touchPoint = Vec4{};
}

// 0x8254A088
void UsesStr_vapourTrailLocator_helper(WingHinges* hinges)
{
    constexpr int32_t kCapsuleSize = 0x40;
    constexpr int32_t kShapeMemoryClass = 39;
    constexpr int32_t kBodySize = 0x200;
    constexpr int32_t kBodyMemoryClass = 45;
    constexpr uint32_t kFilter = 7;
    const float half = hinges->params.bodyLength * 0.5f;
    HavokReferencedObject* const shape =
        hkpCapsuleShape_ctor(AllocHavokObject(kCapsuleSize, kShapeMemoryClass), Scale(kAxisZ, -half),
                             Scale(kAxisZ, half), hinges->params.bodyRadius);
    HavokRigidBodyCinfo info;
    hkpRigidBodyCinfo_ctor(&info);
    info.collisionFilterInfo = kFilter;
    info.shape = shape;
    info.position = Vec4{};
    info.rotation = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    info.mass = hinges->params.bodyMass;
    info.motionType = 1;
    for (int32_t i = 0; i < 3; ++i)
    {
        hinges->bodies[i] = hkpRigidBody_ctorWithCinfo(AllocHavokObject(kBodySize, kBodyMemoryClass), &info);
        hinges->listeners[i] = new WingContactListener;
        hkpEntity_AddCollisionListener(hinges->bodies[i], hinges->listeners[i]);
        HavokEntity_CompactCollisionListeners(hinges->bodies[i]);
    }
    HavokReferencedObject_RemoveReference(shape);
}

void WingHinges_Destroy(WingHinges* hinges)
{
    for (int32_t i = 0; i < 3; ++i)
    {
        hkpEntity_RemoveCollisionListener(hinges->bodies[i], hinges->listeners[i]);
        HavokEntity_CompactCollisionListeners(hinges->bodies[i]);
        hkReferencedObject_removeReference(hinges->bodies[i]);
        hinges->bodies[i] = nullptr;
        delete hinges->listeners[i];
    }
}

// 0x8254A2E8. The middle body lies turned around on the other two; the vehicle doesn't feel the root's hinge.
void vehicleBlockWing_InitClass_callback_helper_8254A2E8(WingHinges* hinges, Entity* vehicle, void* body,
                                                         const Vec4* position, const Vec4* rotation)
{
    const Vec4 kTurnedAround{0.0f, 1.0f, 0.0f, 0.0f}; // half a turn about y
    void* const world = t_threadContext.world;
    hkpWorld_AddEntityBatch(world, hinges->bodies, 3, 1);

    const Matrix44 transform = HavokRigidBody_Transform(body);
    Vec4 root;
    hkVector4_setTransformedPos(&root, &transform, position);
    const Vec4 turn = Quat_Multiply(HavokRigidBody_Rotation(body), *rotation);
    const Vec4 along = Scale(kAxisZ, hinges->params.bodyLength);
    const Vec4 end = Add(root, Quat_Rotate(turn, along));
    for (int32_t i = 0; i < 3; ++i)
    {
        const bool back = i % 2 != 0;
        hinges->startPositions[i] = back ? end : root;
        hinges->startRotations[i] = back ? Quat_Multiply(turn, kTurnedAround) : turn;
        hinges->listeners[i]->vehicle = vehicle;
        HavokWorldObject_SetUserData(hinges->bodies[i], vehicle);
        Common_util_8296B108(hinges->bodies[i], &hinges->startPositions[i], &hinges->startRotations[i]);
    }

    const WingHingeParams& params = hinges->params;
    hinges->hinges[0] = Constraint_CreateMotorizedLimitedHinge(
        body, hinges->bodies[0], *position, kNowhere, Quat_Rotate(*rotation, kAxisY), kAxisY,
        Quat_Rotate(*rotation, kAxisZ), kAxisZ, params.foldedAngle - kSlack, params.unfoldedAngle + kSlack, params.motorForce);
    HavokConstraint_SetMassFactors(hinges->hinges[0], 0.0f, 1.0f);
    hkpWorld_AddConstraint(world, hinges->hinges[0]);
    for (int32_t i = 1; i < 3; ++i)
    {
        hinges->hinges[i] = Constraint_CreateMotorizedLimitedHinge(
            hinges->bodies[i - 1], hinges->bodies[i], along, kNowhere, kAxisY, kAxisY, kAxisZ, kAxisZ,
            FoldedBack(hinges) - kSlack, params.foldedAngle + kSlack, params.motorForce);
        hkpWorld_AddConstraint(world, hinges->hinges[i]);
    }
    hinges->vehicleBody = body;
    hinges->rootPosition = *position;
    hinges->rootRotation = *rotation;
    hinges->isInWorld = 1;
}

// 0x8254A8D8
void vehicleBlockWing_DestroyHinges(WingHinges* hinges)
{
    if (!hinges->isInWorld)
        return;
    void* const world = t_threadContext.world;
    HavokConstraint_ClearMassFactors(hinges->hinges[0]);
    for (int32_t i = 0; i < 3; ++i)
    {
        int32_t result;
        hkpWorld_RemoveConstraint(&result, world, hinges->hinges[i]);
        HavokReferencedObject_RemoveReference(hinges->hinges[i]);
        hinges->hinges[i] = nullptr;
        hinges->listeners[i]->Forget();
    }
    hkpWorld_RemoveEntityBatch(world, hinges->bodies, 3);
    hinges->isInWorld = 0;
}

// 0x8254A9B8
int32_t vehicleBlockWing_InitClass_callback_helper(WingHinges* hinges, float dt)
{
    constexpr float kPast = 0.2f;
    if (!hinges->isInWorld)
        return 0;
    const WingHingeParams& params = hinges->params;
    if (hinges->hingeTimeLeft == 0.0f)
    {
        if (hinges->hinge == kLastHinge)
        {
            hinges->isDone = 1;
        }
        else
        {
            hinges->hinge = std::min(hinges->hinge + 1, kLastHinge);
            hinges->hingeTimeLeft = params.hingeTimes[hinges->hinge];
            AimHinge(hinges->hinges[hinges->hinge], params.foldedAngle);
        }
    }

    // One that touches something and is behind where its time puts it is held back.
    bool heldBack = false;
    for (int32_t i = 0; i < 3; ++i)
    {
        if (!hinges->listeners[i]->Touched())
            continue;
        const float from = i == 0 ? params.foldedAngle : FoldedBack(hinges);
        const float to = i == 0 ? params.unfoldedAngle : params.foldedAngle;
        if (-HavokLimitedHinge_Angle(hinges->hinges[i]) < Math_Remap(hinges->hingeTimeLeft, params.hingeTimes[i], 0.0f, from, to))
            heldBack = true;
        hinges->listeners[i]->Forget();
    }
    if (heldBack)
    {
        hinges->blockedTime += dt;
        if (hinges->blockedTime > params.maxBlockedTime)
            return 0;
    }
    else
    {
        hinges->blockedTime = 0.0f;
    }
    hinges->hingeTimeLeft = std::max(hinges->hingeTimeLeft - dt, 0.0f);

    const Matrix44 body = HavokRigidBody_Transform(hinges->vehicleBody);
    const Vec4 turn = Quat_Multiply(HavokRigidBody_Rotation(hinges->vehicleBody), hinges->rootRotation);
    Matrix44 root;
    hkRotation_setFromQuaternion(&root, &turn);
    hkVector4_setTransformedPos(&root.r[3], &body, &hinges->rootPosition);
    Matrix44 toRoot;
    hkTransform_setInverse(&toRoot, &root);
    for (WingContactListener* const listener : hinges->listeners)
    {
        listener->toRoot = toRoot;
        listener->foldMargin = kPast;
        listener->foldLength = params.bodyLength;
    }
    return 1;
}

// 0x8254AC90
void vehicleBlockWing_InitClass_callback_helper_8254AC90(WingHinges* hinges)
{
    constexpr int32_t kNoHinge = 3;
    hinges->hinge = kNoHinge;
    hinges->isDone = 0;
    hinges->blockedTime = 0.0f;
    hinges->hingeTimeLeft = 0.0f;
    AimHinge(hinges->hinges[0], hinges->params.foldedAngle);
    for (int32_t i = 1; i < 3; ++i)
        AimHinge(hinges->hinges[i], FoldedBack(hinges));
    for (WingContactListener* const listener : hinges->listeners)
    {
        if (listener->Touched())
            listener->Forget();
    }
}

void WingHinges_Unfold(WingHinges* hinges)
{
    hinges->hingeTimeLeft = hinges->params.hingeTimes[0];
    hinges->hinge = 0;
    hinges->isDone = 0;
    AimHinge(hinges->hinges[0], hinges->params.unfoldedAngle);
}
