#pragma once

struct ActorBody;

// Makes the vehicle the body rides, its rideAsset, as it goes into a world, and keeps up with where the two are.
void actorBody_HandleRideMessage(ActorBody* body, void* message); // 0x823CE778
// The vehicle has gone into a world: hides it from others and has its body collide lightly.
void actorBody_StartRiding(ActorBody* body); // 0x823CEB98
// Undoes that and lets go of the vehicle.
void actorBody_StopRiding(ActorBody* body); // 0x823CEC68
