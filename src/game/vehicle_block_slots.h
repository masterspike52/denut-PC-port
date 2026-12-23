#pragma once

#include <cstdint>

#include "core/inline_array.h"
#include "game/asset_handlers.h"
#include "game/vehicle_block_class.h"
#include "game/worlds.h"

// Slots several block classes share. On the Xbox they read a field all of them have at one offset; here each class
// gets its own of the template.

// 0x8261F8A8, slot 0, of the fuel and the stereo. The Xbox gives 1200 bytes and 0x3CC of params for either.
template <typename Block, typename Params>
void VehicleBlockFuel_callback(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Block);
    sizes->paramsSize = sizeof(Params);
}

// 0x8261F118, slot 2, of the boot in a box and the spring: lets go of its action.
template <typename Block>
void vehicleBlockBootInABox_callback(Object* object)
{
    if (auto* const action = static_cast<Block*>(object)->action)
        HavokReferencedObject_RemoveReference(action);
}

// 0x82611B98, slot 21: gives the class's switchState.
template <typename Block>
void vehicleBlockBalloon_callback(VehicleBlock* block, Entity*, int32_t* pair)
{
    pair[1] = 0;
    pair[0] = static_cast<int32_t>(static_cast<const Block*>(block)->switchState);
}

// 0x8261FFF0, slot 21, of the spotlight and the stereo: gives whether it's on.
template <typename Block>
void vehicleBlockSpotlight_callback(VehicleBlock* block, Entity*, int32_t* pair)
{
    pair[1] = 0;
    pair[0] = static_cast<const Block*>(block)->isOn;
}

// 0x82614DC0, slot 20: takes it.
template <typename Block>
void vehicleBlockBalloon_callback_82614DC0(VehicleBlock* block, Entity*, int32_t* pair)
{
    static_cast<Block*>(block)->switchState = pair[0];
}

// 0x8261B050, slot 15: adds the class's wingEntry.
template <typename Block>
void vehicleBlockBalloon_callback_8261B050(VehicleBlock* block, VehiclePhysicsLists* lists)
{
    *static_cast<VehicleWingEntry*>(InlineArray_Push(&lists->wings)) = static_cast<const Block*>(block)->wingEntry;
}

// 0x82602458, slot 24: 2 while an EMP has the vehicle, else 3.
inline int32_t vehicleBlockHorn_Slot24(VehicleBlock*, Entity* vehicle)
{
    return ((vehicle->vehicleFlags & 1) == 0) | 2;
}
