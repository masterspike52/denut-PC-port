#pragma once

#include <cstdint>

#include "core/inline_array.h"
#include "game/asset_handlers.h"
#include "game/vehicle_block_class.h"
#include "game/worlds.h"

// Slots several block classes share. On the Xbox they read a field all of them have at one offset; here each class
// gets its own of the template.

// 0x8261F8A8, GetSize of the fuel and the stereo. The Xbox gives 1200 bytes and 0x3CC of params for either.
template <typename Block, typename Params>
void vehicleBlock_GetClassSizes(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Block);
    sizes->paramsSize = sizeof(Params);
}

// 0x8261F118, Destroy of the boot in a box and the spring: lets go of its action.
template <typename Block>
void vehicleBlock_DestroyAction(Object* object)
{
    if (auto* const action = static_cast<Block*>(object)->action)
        HavokReferencedObject_RemoveReference(action);
}

// 0x82611B98, FillNetPair: gives the class's switchState.
template <typename Block>
void vehicleBlock_FillNetPairFromSwitch(VehicleBlock* block, Entity*, int32_t* pair)
{
    pair[1] = 0;
    pair[0] = static_cast<int32_t>(static_cast<const Block*>(block)->switchState);
}

// 0x8261FFF0, FillNetPair of the spotlight and the stereo: gives whether it's on.
template <typename Block>
void vehicleBlock_FillNetPairFromIsOn(VehicleBlock* block, Entity*, int32_t* pair)
{
    pair[1] = 0;
    pair[0] = static_cast<const Block*>(block)->isOn;
}

// 0x82614DC0, TakeNetPair: takes it.
template <typename Block>
void vehicleBlock_TakeNetPairAsSwitch(VehicleBlock* block, Entity*, int32_t* pair)
{
    static_cast<Block*>(block)->switchState = pair[0];
}

// 0x8261B050, AddToPhysicsLists: adds the class's thrusterEntry.
template <typename Block>
void vehicleBlock_AddThrusterToPhysicsLists(VehicleBlock* block, VehiclePhysicsLists* lists)
{
    *static_cast<VehicleThrusterEntry*>(InlineArray_Push(&lists->thrusters)) = static_cast<const Block*>(block)->thrusterEntry;
}

// 0x82602458, CanFire: 2 while an EMP has the vehicle, else 3.
inline int32_t vehicleBlock_CanFireUnlessEmp(VehicleBlock*, Entity* vehicle)
{
    return ((vehicle->vehicleFlags & 1) == 0) | 2;
}
