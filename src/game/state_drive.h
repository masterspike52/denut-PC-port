#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/entity.h"
#include "game/objects.h"

struct EntityAudioPoint10;

const ObjectClass* EntityStateDriveBuggy_GetClass();   // 0x82206C40
const ObjectClass* EntityStateDriveVehicle_GetClass(); // 0x82205278, in state_drive_vehicle.cpp

// Shows the crosshair cursor of the entity's player in the middle of the screen, or hides it.
bool entityStateDriveBuggy_util_8255A648(Entity* entity, int32_t shown); // 0x8255A648

// What the states of sitting in something share.
Entity_1A0* entityStateDriveVehicle_util_helper_8229C240(Entity* entity); // 0x8229C240, makes its attachment
int32_t entityStateDriveVehicle_util_8229C048(Entity* entity, Entity* parent); // 0x8229C048, goes under the parent
// Puts it at the point turned to the angles, in its parent's space.
int32_t entityStateDriveVehicle_util_8223CB18(Entity* entity, const Vec4* position, const float* angles); // 0x8223CB18
// Sets its ride and the seat, refreshing its buttons as that changes.
void entityStateDriveVehicle_util_823D0AF0(Entity* entity, Entity* vehicle, Entity_C40* seat); // 0x823D0AF0
// Where one gets in the seat from and the angles there; point is one of the seat's, as firstPoint, or null.
void entityStateDriveVehicle_util(const Entity_C40* seat, const EntityAudioPoint10* point, Vec4* position,
                                  float* angles); // 0x821EE548

// A rider's entry on its vehicle's riderPads list, 24 bytes on the Xbox.
struct VehicleRiderEntry : Entity_18E8
{
    uint8_t isCounted; // 0x14, set while it has raised the vehicle's noCarryCount
};
// Gives the rider's three buttons the icon of the block it sits in.
void entityStateDriveVehicle_shared_helper_82552CB8(const Entity* vehicle, const Entity* entity); // 0x82552CB8
// Puts the rider in the seat's place, 0 to 2, and takes it out; both give what Common_util_8223EBF0 does.
int32_t entityStateDriveVehicle_shared_825F6988(Entity* vehicle, Entity_C40* seat, uint32_t place,
                                                Entity* rider); // 0x825F6988
int32_t entityStateDriveVehicle_shared_825F6B40(Entity* vehicle, Entity_C40* seat, uint32_t place,
                                                Entity* rider); // 0x825F6B40
// Adds the rider's entry to the vehicle's list, with its dials, and takes it off.
void entityStateDriveVehicle_shared_825EE120(Entity* vehicle, const Entity_C40* seat,
                                             VehicleRiderEntry* entry); // 0x825EE120
void entityStateDriveVehicle_shared_825EE1C0(Entity* vehicle, VehicleRiderEntry* entry); // 0x825EE1C0
void UsesStr_Container_MPRewindDial(const Entity* vehicle, Profile* player); // 0x825FA828, the player's dials

// Joining two vehicles.
// The middle of the blocks by their masses, from the centroid, in the world.
void entityStateDriveVehicle_util_helper_8254D7B0(const Entity_1498* begin, const Entity_1498* end,
                                                  const Vec4* centroid, const Vec4* position, const Vec4* rotation,
                                                  Vec4* out); // 0x8254D7B0
// Joins what's held to the vehicle at the packed cell and turn; shift gets how far the vehicle's own cells moved. hold
// keeps it at the height it's held at. Gives whether what was held had blocks.
int32_t entityStateDriveVehicle_util_8254B9E0(Entity* vehicle, Entity* held, const uint32_t* cell, int32_t turn,
                                              uint32_t* shift, int32_t hold, int32_t extra); // 0x8254B9E0
// Joins other's blocks to a local vehicle at the packed offset, turned by the rotation; whether it did.
int32_t entityStateDriveVehicle_util_8254BCF0(Entity* vehicle, Entity* other, const uint32_t* offset,
                                              const Vec4* rotation); // 0x8254BCF0
