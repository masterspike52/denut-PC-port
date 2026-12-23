#pragma once

struct EntityAC8;

// Makes the vehicle the body rides, its rideAsset, as it goes into a world, and keeps up with where the two are.
void banjoactorBody_util_823CE778(EntityAC8* body, void* message); // 0x823CE778
// The vehicle has gone into a world: hides it from others and has its body collide lightly.
void banjoactorBody_util_helper(EntityAC8* body); // 0x823CEB98
// Undoes that and lets go of the vehicle.
void banjoactorBody_util_helper_823CEC68(EntityAC8* body); // 0x823CEC68
