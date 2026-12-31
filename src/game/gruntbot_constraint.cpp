#include "game/gruntbot_constraint.h"

#include <cfloat>

#include "game/asset_handlers.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/objects.h"
#include "game/vehicle_placement.h"
#include "game/world_effects.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"

namespace
{
struct ConstraintNotificationMessage : WorldMessage // objMsgId_Banjo_Avatar_ConstraintNotification, 48 bytes on Xbox
{
    Entity* entity; // 0x04, the entity held
    void* holder;   // 0x08, the constraint's
    int32_t isHeld; // 0x0C, clear when it lets go
    Vec4 point;     // 0x10, the point it's held at
    VehicleBlock* block; // 0x20, the block of the target it's held to, if the target set hasBlock
    int32_t hasBlock; // 0x24
    uint8_t unk28[8];
};
struct VehiclePairMessage : WorldMessage // what the constraint reads of the vehicle break-up and merge messages
{
    Entity* vehicle; // 0x04
    union
    {
        Entity* mergedVehicle; // 0x08, the merge's vehicle
        uint32_t cell;         // the break-up's
    };
    Entity* splitVehicle; // 0x0C, the break-up's split vehicle
};

// Where the block is in the world, or the vehicle without one.
Vec4 HoldOrigin(Entity* vehicle, const VehicleBlock* block)
{
    if (!block)
        return vehicle->position;
    const uint32_t cell = block->cell;
    Vec4 out;
    Vehicle_GridPosToWorld(block->vehicle, &cell, &out);
    return out;
}

// Holds the same point of the vehicle instead, the constraint to be made again.
void MoveTo(GruntbotConstraint* constraint, Entity* vehicle)
{
    const Vec4 point = GruntbotConstraint_GetWorldPoint(constraint);
    const Vec4 local = GruntbotConstraint_GetLocalPoint(vehicle, constraint->targetBlock, &point);
    constraint->target = vehicle;
    constraint->localPoint = local;
}

void* AllocConstraintPart(int32_t size)
{
    constexpr int32_t kConstraintMemoryClass = 44;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, size, kConstraintMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = static_cast<uint16_t>(size);
    return memory;
}
} // namespace

// 0x8253CA00
void GruntbotConstraint_Create(GruntbotConstraint* constraint)
{
    constexpr int32_t kBallAndSocketSize = 0x50;
    constexpr int32_t kMalleableSize = 0x20;
    constexpr int32_t kBreakableSize = 0x2C;
    constexpr int32_t kInstanceSize = 0x2C;
    constexpr float kStrength = 0.5f;
    void* const body = constraint->heldEntity->rigidBody;
    void* const target = constraint->target->rigidBody;
    void* const world = HavokEntity_World(body);
    const Vec4 point = GruntbotConstraint_GetWorldPoint(constraint);

    HavokReferencedObject* const ball = hkpBallAndSocketConstraintData_ctor(AllocConstraintPart(kBallAndSocketSize));
    Matrix44 bodyTransform;
    Matrix44 targetTransform;
    HavokRigidBody_GetCurrentTransform(&targetTransform, target);
    HavokRigidBody_GetCurrentTransform(&bodyTransform, body);
    hkpBallAndSocketConstraintData_SetInWorldSpace(ball, &bodyTransform, &targetTransform, &point);
    HavokReferencedObject* const malleable = hkpMalleableConstraintData_ctor(AllocConstraintPart(kMalleableSize), ball);
    hkpMalleableConstraintData_SetStrength(malleable, kStrength);
    HavokReferencedObject* data = malleable;
    if (constraint->isBreakable)
    {
        // Its reference stays with breakableData, which GruntbotConstraint_Destroy lets go of.
        data = hkpBreakableConstraintData_ctor(AllocConstraintPart(kBreakableSize), malleable);
        HavokBreakableData_SetLimit(data, constraint->breakThreshold);
        HavokBreakableData_SetRemovesWhenBroken(data, 0);
        constraint->breakableData = data;
    }
    constraint->constraint = hkpConstraintInstance_ctor(AllocConstraintPart(kInstanceSize), body, target, data, 1);
    HavokConstraint_SetUserData(constraint->constraint, HavokConstraintData_UserData(data));
    HavokConstraint_SetName(constraint->constraint, "GruntbotConstraint");
    hkpWorld_AddConstraint(world, constraint->constraint);
    HavokReferencedObject_RemoveReference(ball);
    HavokReferencedObject_RemoveReference(malleable);

    // The velocity the target has at the point.
    const Vec4 centre = HavokEntity_CenterOfMass(target);
    const Vec4 arm{point.x - centre.x, point.y - centre.y, point.z - centre.z, 0.0f};
    const Vec4 turn = Vec3_Cross(HavokRigidBody_AngularVelocity(target), arm);
    const Vec4 own = HavokRigidBody_LinearVelocity(target);
    const Vec4 velocity{turn.x + own.x, turn.y + own.y, turn.z + own.z, turn.w + own.w};
    hkpRigidBody_setLinearVelocity(body, &velocity);
    const Vec4 still{0.0f, 0.0f, 0.0f, 0.0f};
    hkpRigidBody_setAngularVelocity(body, &still);
}

// 0x8253C6D0
void GruntbotConstraint_Destroy(GruntbotConstraint* constraint)
{
    if (HavokReferencedObject* const held = constraint->constraint)
    {
        if (HavokConstraint_Owner(held))
        {
            int32_t result;
            hkpWorld_RemoveConstraint(&result, HavokEntity_World(HavokConstraint_Entity(held, 1)), held);
        }
        HavokReferencedObject_RemoveReference(held);
        constraint->constraint = nullptr;

        ConstraintNotificationMessage message{};
        WorldMessage_Init(&message, kObjMsgBanjoAvatarConstraintNotification);
        message.entity = constraint->heldEntity;
        message.holder = constraint->holder;
        message.isHeld = 0;
        message.hasBlock = 0;
        // The target is already gone if its removal cleared it, which the Xbox doesn't check.
        if (Entity* const target = constraint->target)
            target->objectClass->handleMessage(reinterpret_cast<Object*>(target), &message);
    }
    if (constraint->breakableData)
    {
        HavokReferencedObject_RemoveReference(constraint->breakableData);
        constraint->breakableData = nullptr;
    }
    if (constraint->beam)
    {
        GravityGunBeam_Stop(constraint->beam);
        constraint->beam = nullptr;
    }
}

// 0x8253C540
void GruntbotConstraint_Attach(GruntbotConstraint* constraint, Entity* entity, Entity* holder, Entity* target,
                                        const Vec4* point, int32_t isBreakable, float breakThreshold, float endBreakThreshold, float thresholdTime)
{
    constraint->isDone = 0;
    constraint->needsRemake = 0;
    GruntbotConstraint_Destroy(constraint);
    constraint->heldEntity = entity;
    constraint->holder = holder;
    constraint->target = target;
    constraint->isBreakable = isBreakable;
    constraint->breakThreshold = breakThreshold;
    constraint->endBreakThreshold = endBreakThreshold;
    constraint->currentThreshold = breakThreshold;
    constraint->thresholdTime = thresholdTime;
    constraint->thresholdTimeLeft = thresholdTime;
    constraint->unk5C = FLT_MAX;

    ConstraintNotificationMessage message{};
    WorldMessage_Init(&message, kObjMsgBanjoAvatarConstraintNotification);
    message.entity = entity;
    message.holder = holder;
    message.isHeld = 1;
    message.point = *point;
    message.block = nullptr;
    message.hasBlock = 0;
    target->objectClass->handleMessage(reinterpret_cast<Object*>(target), &message);
    if (message.hasBlock)
    {
        constraint->targetBlock = message.block;
        if (holder)
            holder->targetVehicle = message.block->vehicle;
    }
    constraint->localPoint = GruntbotConstraint_GetLocalPoint(constraint->target, constraint->targetBlock, point);
    if (constraint->beam)
    {
        GravityGunBeam_Stop(constraint->beam);
        constraint->beam = nullptr;
    }
    constraint->beam = new GravityGunBeam(entity->world, entity, entity, 1, 0, 1, false, point, true);
    GruntbotConstraint_Create(constraint);
    constraint->needsRemake = 0;
}

// 0x8253C9B0
bool GruntbotConstraint_IsHolding(const GruntbotConstraint* constraint)
{
    if (!constraint->constraint)
        return constraint->needsRemake != 0;
    return !constraint->breakableData || HavokBreakableConstraint_RuntimeByte(constraint->constraint, constraint->breakableData) == 0;
}

// 0x8253CC50
Vec4 GruntbotConstraint_GetLocalPoint(Entity* vehicle, const VehicleBlock* block, const Vec4* point)
{
    const Vec4 origin = HoldOrigin(vehicle, block);
    const Vec4& turn = vehicle->rotation;
    return Quat_Rotate(Vec4{-turn.x, -turn.y, -turn.z, turn.w},
                       Vec4{point->x - origin.x, point->y - origin.y, point->z - origin.z, 0.0f});
}

// 0x8253CD80
Vec4 GruntbotConstraint_GetWorldPoint(const GruntbotConstraint* constraint)
{
    const Vec4 origin = HoldOrigin(constraint->target, constraint->targetBlock);
    const Vec4 offset = Quat_Rotate(constraint->target->rotation, constraint->localPoint);
    return Vec4{origin.x + offset.x, origin.y + offset.y, origin.z + offset.z, origin.w + offset.w};
}

// 0x8253C800
void GruntbotConstraint_HandleMessage(GruntbotConstraint* constraint, void* message)
{
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (removed == constraint->heldEntity && GruntbotConstraint_IsHolding(constraint))
        {
            GruntbotConstraint_Destroy(constraint);
            constraint->heldEntity = nullptr;
        }
        if (constraint->target && constraint->target == removed)
        {
            if (GruntbotConstraint_IsHolding(constraint))
                GruntbotConstraint_Destroy(constraint);
            constraint->needsRemake = 0;
            constraint->target = nullptr;
            constraint->targetBlock = nullptr;
        }
        break;
    }
    case kObjMsgSceneRigidBodyRemoved:
    {
        void* const body = static_cast<const WorldMessageRigidBody*>(message)->body;
        if (constraint->target && (!body || HavokEntity_UserData(body) == constraint->target))
            GruntbotConstraint_Destroy(constraint);
        break;
    }
    case kObjMsgBanjoSceneVehicleBreakUp:
    {
        const auto* const split = static_cast<const VehiclePairMessage*>(message);
        if (split->vehicle != constraint->target && split->splitVehicle != constraint->target)
            break;
        if (constraint->targetBlock)
            MoveTo(constraint, constraint->targetBlock->vehicle == split->vehicle ? split->vehicle : split->splitVehicle);
        constraint->needsRemake = 1;
        break;
    }
    case kObjMsgBanjoSceneVehicleMerge:
    {
        const auto* const merge = static_cast<const VehiclePairMessage*>(message);
        if (merge->vehicle != constraint->target && merge->mergedVehicle != constraint->target)
            break;
        if (constraint->targetBlock && constraint->targetBlock->vehicle == merge->vehicle)
        {
            if (constraint->constraint)
                GruntbotConstraint_Destroy(constraint);
            MoveTo(constraint, merge->mergedVehicle);
        }
        constraint->needsRemake = 1;
        break;
    }
    default:
        break;
    }
}
