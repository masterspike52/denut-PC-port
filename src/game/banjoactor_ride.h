#pragma once

#include <cstdint>

struct BlockMessageVehicleAvailable;
struct Entity;
struct EntityAC8;
struct Entity_C40;
struct VehicleBlock;
struct Vec4;

// The seats an actor of type 36 can take, and what it picks up and puts in containers.

// Takes the message's seat over the one it has when it can get in and that's the better one.
void banjoactor_HandleMessage_helper_823D1448(Entity* entity, BlockMessageVehicleAvailable* message); // 0x823D1448
// Whether a seat at the point is better than the one it has; places is set when the seat's block has a second place.
bool banjoactor_HandleMessage_helper_823D15B0(const Entity* entity, const Entity* vehicle, const Vec4* point,
                                              int32_t places); // 0x823D15B0
// Whether the seat is of one of the kinds (2 the driver's, 4 a hanging one, 8 a passenger's) and the one it has isn't.
bool banjoactor_HandleMessage_helper_823D1688(const Entity* entity, const Entity_C40* seat, int32_t kinds); // 0x823D1688
// Whether the entity may take the seat, looking from the point when given; ignoresTilt set, however it's turned.
bool banjoactor_util_82541310(Entity* vehicle, Entity* entity, Entity_C40* seat, const Vec4* from,
                              int32_t ignoresTilt); // 0x82541310

void Common_util_82205AF0(EntityAC8* body); // 0x82205AF0, picks up its pickUpBody once it may
void Common_util_helper_823A5C58(Entity* entity, int32_t apply); // 0x823A5C58, ends its centerOfMassShift

// What it holds goes in the container, as carried fits it; false when the body is too far off.
bool banjoactor_Slot6_helper_8253DA18(Entity* entity, void* held, Entity* vehicle, const Entity* carried,
                                      const VehicleBlock* container); // 0x8253DA18
void banjoactor_Slot6_helper_8253DCB8(Entity* vehicle, const VehicleBlock* container,
                                      const Entity* carried, float* angles); // 0x8253DCB8, how it's turned in there
