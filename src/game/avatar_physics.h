#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/entity.h"
#include "game/worlds.h"

struct AvatarParams;
class Actuator;

// The two sounds of something swinging: one loops while it moves, one plays as it reaches the end of its swing.
struct SwingSound
{
    AudioEmitterHandle swingEmitter; // 0x00
    int32_t isSwingPlaying;          // 0x0C, set while swingEmitter plays
    int32_t soundEntry;              // 0x10, its 72-byte entry in g_interactSounds
    float lastAngle;                 // 0x14, the angle last step
    float hitDelay;                  // 0x18, how long until hitEmitter can play again
    int32_t isHitPlaying;            // 0x1C, set while hitEmitter plays
    AudioEmitterHandle hitEmitter; // 0x20
    float hitForce;                // 0x2C, how hard that one hit
};

// An element of an entity's swings: a constraint and the sounds of its swing. 96 bytes on the Xbox.
struct Entity_490
{
    Vec4 position;     // 0x00, where it is
    Vec4 relativeSpin; // 0x10, how fast its first body turns against the second
    void* constraint;  // 0x20, the hkpConstraintInstance
    float minAngle;    // 0x24, a hinge's lowest angle
    float maxAngle;    // 0x28, its highest
    float angle;       // 0x2C, its angle now
    SwingSound sound; // 0x30
};

// The avatar_Init and avatar_Destroy steps for its physics.
void avatar_InitPhysics(Entity* entity, const AvatarParams* params); // 0x8229E7A8
void avatar_Init_helper_8229F0C0(Entity* entity);                    // 0x8229F0C0
void avatar_Init_helper_822ACF50(Entity* entity, const AssetId* id, float mass); // 0x822ACF50, its probe from an asset
void avatar_DestroyPhysics(Entity* entity);                          // 0x8229EAC0
void avatar_Destroy_helper_822D6890(HavokAsset* asset);              // 0x822D6890, its objects nobody else holds

void SwingSound_Update(SwingSound* sound, Entity* entity, const Vec4* position, const Vec4* turn, float angle,
                       float min, float max); // 0x822668A8

// What avatar_Slot6 (0x82217398) steps an entity with once the physics have run, in its order.
void avatar_Slot6_helper_822177E0(Entity* entity, GameWorld* world); // 0x822177E0, places it by its body
void avatar_util_822ACA40(Entity* entity);           // 0x822ACA40, its body takes filter info 17 without collidesCount
void avatar_Slot6_helper_822ACBD8(Entity* entity);   // 0x822ACBD8, lets go of riderPhantom once nothing overlaps it
void avatar_Slot6_helper_822169B8(Entity* entity);   // 0x822169B8, its probe's water
void avatar_shared_82216908(Entity* entity);         // 0x82216908, the Xbox passes &entity->probe
void avatar_shared_82216908(Entity_758* entry);      // likewise its probe
void avatar_Slot6_helper_822A06B0(Entity* entity);   // 0x822A06B0, its constraints and collision listeners
void avatar_Slot6_helper_822171C8(Entity* entity);   // 0x822171C8, its bodyParts and movingParts
void avatar_Slot6_helper_82348A98(Entity_758* entry, GameWorld* world, int32_t replaying); // 0x82348A98
void avatar_Slot6_helper_823494D8(Entity_758* entry, GameWorld* world); // 0x823494D8, the entry joins it
void avatar_Slot6_helper_82218998(Entity* entity);   // 0x82218998, its actuator
void Group82218998(Entity* entity);                  // 0x8221CB58, where a remote one is told to be
void Group82218998_8229F890(Entity* entity);         // 0x8229F890
void Group82218998_8229F290(Entity* entity);         // 0x8229F290
void avatar_Slot6_helper(Entity* entity);            // 0x822167B0, its ragdoll's bodies
void avatar_Slot6_helper_8229EF18(Entity* entity);   // 0x8229EF18

// Turns what the actuator holds to targetRotation, then secondTargetRotation; lets it go when it gets there, stops
// turning or takes too long.
void avatar_shared(Entity_310* hold, Actuator* actuator, void* body, Entity* entity,
                   const Vec4* rotation);                                              // 0x82213BE8
bool avatar_shared_helper_822AB018(const Vec4& a, const Vec4& b); // 0x822AB018, whether the rotations nearly match
float avatar_util_822AAA10(const Vec4& rotation, const Vec4& axis); // 0x822AAA10, the rotation's angle about the axis

// avatar_flip.cpp. Has the body's actuator turn it over: with turnsUpright set about whichever of its axes suits, else
// away from what stands at the position. False when there's no body to turn or the last turn has just begun.
bool avatar_util_822A98D0(Entity* entity, void* body, int32_t turnsUpright, const Vec4* position, const Vec4* rotation,
                          int32_t isForced, int32_t ignoresUpVector); // 0x822A98D0
// The rotations a quarter turn at a time about the body's axis: 0 with only out1 set, 1 when it goes on to out2.
// With up not along the axis, it stops where up ends highest; turns is in quarters and score how high up got.
int32_t avatar_shared_822A9CF0(const Vec4* rotation, const Vec4* axis, float sign, float start, const Vec4* up,
                               Vec4* out1, Vec4* out2, float* turns, float* score); // 0x822A9CF0
// The body's axis to turn about, away from what's at the target, and a quarter turn with its sign.
void avatar_util_helper_822AA378(const Vec4* position, const Vec4* rotation, const Vec4* targetPosition,
                                 const Vec4* targetRotation, Vec4* axis, float* angle); // 0x822AA378
void avatar_util_helper_822AA838(Entity_310* hold, Actuator* actuator, void* body, const Vec4* rotation); // 0x822AA838
// Picks the turn that gets up highest; prefer counts those about the body's Z double.
void avatar_util_helper_822AADF0(Entity_310* hold, int32_t prefer, const Vec4* rotation, const Vec4* up); // 0x822AADF0

// Watches with a phantom for the bodies already touching the entity, whose contacts it rejects until they part.
void avatar_util_82217618(Entity* entity); // 0x82217618
// Whether the body, the entity's own when null, would touch nothing at the position. With ignoresUnmovable set the
// bodies that can't move don't count; filterInfo -1 takes the body's.
bool banjoactor_util_822AC980(Entity* entity, void* body, int32_t ignoresUnmovable, uint32_t filterInfo, const Vec4& position,
                              const Vec4& rotation); // 0x822AC980
