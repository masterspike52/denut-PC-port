#include "game/vehicle_block_towbar.h"

#include <cstdint>

#include "core/math.h"
#include "game/multiplayer.h"
#include "game/rope_ends.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_slots.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"

using namespace BlockMath;

namespace
{
constexpr uint32_t kHitByEmp = 1; // the vehicle's vehicleFlags
constexpr int32_t kMagnetPoint = 19;
constexpr int32_t kNotARopes = 2;  // the end's which, for one that isn't a rope's
constexpr int32_t kDrivers = 2;    // what Vehicle_CountRiders counts
constexpr uint8_t kJoinedValue = 0; // its model's value

VehicleBlockTowbar* Towbar(VehicleBlock* block)
{
    return static_cast<VehicleBlockTowbar*>(block);
}

RopeEndMagnet* Magnet(const VehicleBlockTowbar* self)
{
    return static_cast<RopeEndMagnet*>(self->magnet);
}

void StopBeam(VehicleBlockTowbar* self)
{
    if (!self->beam)
        return;
    GravityGunBeam_Stop(self->beam);
    self->beam = nullptr;
}

// The inlined switch of whether it looks for others and others may take it.
void SetLooking(RopeEndMagnet* magnet, int32_t looking)
{
    magnet->seeksOthers = looking;
    magnet->acceptsOthers = looking;
}

// The cell the magnet faces, and the way there.
uint32_t FacedCell(const VehicleBlock* block, Vec4* direction)
{
    uint32_t cell = block->cell;
    *direction = Quat_Rotate(kBlockTurns[block->turn], kAxisZ);
    PackedGridPos_AddVector(&cell, direction, 1);
    return cell;
}
} // namespace

// 0x82621C28. The Xbox gives its own 1408 bytes.
void vehicleBlockTowbar_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockTowbar);
    sizes->paramsSize = sizeof(VehicleBlockTowbarParams);
}

// 0x82621C40
const ObjectClass* VehicleBlockTowbar_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockTowbar_InitClass>();
}

// 0x82621C88
void vehicleBlockTowbar_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockTowbar_GetSize;
    table->init = vehicleBlockTowbar_Init;
    table->destroy = vehicleBlockTowbar_Destroy;
    table->handleMessage = vehicleBlockTowbar_HandleMessage;
    table->attachToVehicle = vehicleBlockTowbar_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockTowbar_DetachFromVehicle;
    table->update = vehicleBlockTowbar_Update;
    table->secondUpdate = vehicleBlockTowbar_SecondUpdate;
    table->enterWorld = vehicleBlockTowbar_EnterWorld;
    table->leaveWorld = vehicleBlockTowbar_LeaveWorld;
    table->fire = vehicleBlockTowbar_Fire;
    table->stopFire = vehicleBlockTowbar_StopFire;
    table->canFire = vehicleBlock_CanFireUnlessEmp;
}

// 0x82621D48
int32_t vehicleBlockTowbar_Init(Object* object, const ObjCreateParams* created)
{
    auto* const self = static_cast<VehicleBlockTowbar*>(object);
    const auto* const params = static_cast<const VehicleBlockTowbarParams*>(created);
    self->magnetPointKind = kMagnetPoint;
    if (!g_isOnline)
        self->magnet = RopeEndMagnet_Create(params->magnetReach, params->magnetRadius);
    self->unk48C = 0;
    self->magnetTurn = params->magnetTurn;
    self->showsJoined = 0;
    self->joinedSoundDelay = 0.0f;
    self->beam = nullptr;
    self->joinedSound = params->joinedSound;
    self->partSound = params->partSound;
    self->joinSound = params->joinSound;
    vehicleBlock_SetModelValue(self, kJoinedValue, 0);
    return 1;
}

// 0x82621E00
void vehicleBlockTowbar_Destroy(Object* object)
{
    auto* const self = static_cast<VehicleBlockTowbar*>(object);
    if (self->magnet)
        RopeEndMagnet_Destroy(self->magnet);
    StopBeam(self);
}

// 0x82621E70
void vehicleBlockTowbar_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockTowbar*>(object);
    RopeEndMagnet* const magnet = Magnet(self);
    switch (*static_cast<const int32_t*>(message))
    {
    case kObjMsgSceneRigidBodyRemoved:
    {
        const void* const body = static_cast<const WorldMessageRigidBody*>(message)->body;
        if (magnet && (!body || body == self->vehicle->rigidBody || (magnet->isJoined && body == magnet->partnerBody)))
            RopeEndMagnet_LetGo(magnet);
        break;
    }
    case kObjMsgBanjoAvatarFindMagnet:
    {
        auto* const find = static_cast<WorldMessageFindMagnet*>(message);
        if (magnet && magnet->phantom == find->phantom)
        {
            find->ropeEnd = magnet;
            find->direction =
                Quat_Rotate(Quat_FromMatrix(self->transform), Quat_Rotate(kBlockTurns[self->magnetTurn], kAxisX));
            find->position = self->transform.r[3];
        }
        break;
    }
    case kVehicleMsgGetConnectedVehicle:
    {
        auto* const connected = static_cast<VehicleMessageConnectedVehicle*>(message);
        if (!magnet)
            break;
        if (magnet->isJoined)
        {
            connected->vehicle = magnet->partner ? magnet->partner->owner : nullptr;
            connected->block = magnet->partner ? magnet->partner->block : nullptr;
        }
        else
        {
            connected->block = vehicleBlockTowbar_FindFacedTowbar(self, self->vehicle);
            if (connected->block)
                connected->vehicle = self->vehicle;
        }
        break;
    }
    default:
        break;
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x826222C8
int32_t vehicleBlockTowbar_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                 uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0xA03;
    auto* const self = Towbar(block);
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    self->joinedSoundHandle = Block_MakeSound(vehicle, self->joinedSound, vehicleBlock_PlaceSoundAtVehicle);
    self->partSoundHandle = Block_MakeSound(vehicle, self->partSound, vehicleBlock_PlaceSoundAtVehicle);
    self->joinSoundHandle = Block_MakeSound(vehicle, self->joinSound, vehicleBlock_PlaceSoundAtVehicle);
    return 1;
}

// 0x82622388
void vehicleBlockTowbar_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Towbar(block);
    Block_DropSound(vehicle, self, self->joinedSoundHandle);
    Block_DropSound(vehicle, self, self->partSoundHandle);
    Block_DropSound(vehicle, self, self->joinSoundHandle);
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x82622410
void vehicleBlockTowbar_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kJoinTime = 1.3334f;
    auto* const self = Towbar(block);
    if (RopeEndMagnet* const magnet = Magnet(self))
    {
        RopeEndMagnet_Step(magnet, dt);
        const bool faced = vehicleBlockTowbar_FindFacedTowbar(self, self->vehicle) != nullptr;
        const bool joined = magnet->isJoined || faced;
        if (self->showsJoined && joined)
        {
            if (self->joinedSoundDelay > 0.0f)
            {
                self->joinedSoundDelay -= dt;
                if (self->joinedSoundDelay <= 0.0f)
                {
                    Block_StopSound(vehicle, self, self->joinSoundHandle);
                    if (Vehicle_CountRiders(vehicle, kDrivers))
                        Block_PlayAtBlock(vehicle, self, self->joinedSoundHandle);
                }
            }
        }
        else if (self->showsJoined)
        {
            Block_StopSound(vehicle, self, self->joinSoundHandle);
            if (Vehicle_CountRiders(vehicle, kDrivers))
                Block_PlayAtBlock(vehicle, self, self->partSoundHandle);
            vehicleBlock_SetModelValue(self, kJoinedValue, 0);
            StopBeam(self);
            self->showsJoined = 0;
        }
        else if (joined)
        {
            if (Vehicle_CountRiders(vehicle, kDrivers))
                Block_PlayAtBlock(vehicle, self, self->joinSoundHandle);
            vehicleBlock_SetModelValue(self, kJoinedValue, 1);
            self->beam = Block_IsReplaying()
                               ? nullptr
                               : new GravityGunBeam(vehicle->world, nullptr, nullptr, 1, 1, 2, false, nullptr, false);
            self->showsJoined = 1;
            self->joinedSoundDelay = kJoinTime;
        }
    }
    vehicleBlock_Update(self, vehicle, dt);
}

// 0x82622700. Lets go or looks again, lays the beam and has the magnet follow the block.
void vehicleBlockTowbar_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Towbar(block);
    if (RopeEndMagnet* const magnet = Magnet(self))
    {
        if (vehicle->vehicleFlags & kHitByEmp)
        {
            RopeEndMagnet_LetGo(magnet);
            SetLooking(magnet, 0);
        }
        else if (vehicle->editorCount > 0)
        {
            SetLooking(magnet, 0);
        }
        else if (!vehicle->isPickedUp && !self->buttonIsHeld)
        {
            SetLooking(magnet, 1);
            magnet->makesConstraint = 1;
        }
        else
        {
            RopeEndMagnet_LetGo(magnet);
            SetLooking(magnet, 0);
        }

        const Vec4 position = self->transform.r[3];
        const Vec4 rotation = Quat_Multiply(Quat_FromMatrix(self->transform), kBlockTurns[self->magnetTurn]);
        if (GravityGunBeam* const beam = self->beam)
        {
            const VehicleBlock* const other = magnet->partner ? magnet->partner->block : nullptr;
            beam->mayStep = 1;
            beam->start = position;
            beam->end = other ? other->transform.r[3] : self->facesOwnTowbar ? self->facedPosition : position;
            GravityGunBeam_UpdateLocators(beam, true);
            GravityGunBeam_SnapBoltsToTargets(beam);
        }
        RopeEndMagnet_LateStep(magnet, &position, &rotation);
    }
    vehicleBlock_UpdateShapeCollision(self, vehicle, dt);
}

// 0x82622AD8. Puts the magnet into the world, unless a block of the vehicle covers it.
void vehicleBlockTowbar_EnterWorld(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Towbar(block);
    if (self->magnet)
    {
        Vec4 direction;
        const uint32_t cell = FacedCell(self, &direction);
        if (!VehicleBlockGrid_GetCell(&vehicle->blockGrid, &cell))
        {
            Vec4 pivot;
            vehicleBlock_GetPointPlacement(self, static_cast<uint16_t>(self->magnetPointKind), &pivot, nullptr, nullptr, nullptr);
            RopeEndMagnet_AddToWorld(self->magnet, vehicle, nullptr, self,
                                                                  vehicle->rigidBody, self->model, &pivot, kNotARopes);
        }
    }
    vehicleBlock_EnterWorld(self, vehicle, world);
}

// 0x82622C50
void vehicleBlockTowbar_LeaveWorld(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    if (RopeEnd* const magnet = Towbar(block)->magnet)
        RopeEndMagnet_RemoveFromWorld(magnet);
    vehicleBlock_LeaveWorld(block, vehicle, world);
}

// 0x82622CB8
void vehicleBlockTowbar_Fire(VehicleBlock* block, Entity*, int32_t)
{
    Towbar(block)->buttonIsHeld = 1;
}

// 0x82622CC8
void vehicleBlockTowbar_StopFire(VehicleBlock* block, Entity*, int32_t)
{
    Towbar(block)->buttonIsHeld = 0;
}

// 0x82622CD8
VehicleBlock* vehicleBlockTowbar_FindFacedTowbar(VehicleBlockTowbar* towbar, Entity* vehicle)
{
    constexpr uint16_t kTowbarBlueprint = 7; // a towbar's kind
    constexpr float kFacing = -0.9f;
    if (vehicle->editorCount > 0)
    {
        Vec4 direction;
        const uint32_t cell = FacedCell(towbar, &direction);
        VehicleBlock* const other = VehicleBlockGrid_GetCell(&vehicle->blockGrid, &cell);
        if (other && other->kind == kTowbarBlueprint &&
            Dot3(direction, Quat_Rotate(kBlockTurns[other->turn], kAxisZ)) < kFacing)
        {
            towbar->facesOwnTowbar = 1;
            towbar->facedPosition = other->transform.r[3];
            return other;
        }
    }
    towbar->facesOwnTowbar = 0;
    towbar->facedPosition = towbar->transform.r[3];
    return nullptr;
}
