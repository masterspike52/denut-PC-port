#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/objects.h"

struct ActorState;
struct Entity;
struct EntityAC8;
struct WorldPad;

// A point of a climb pole, 48 bytes.
struct ClimbPolePoint
{
    Vec4 position;      // 0x00, where
    float direction[3]; // 0x10, the way to the next point
    float length;       // 0x1C, how far that is
    float angles[3];    // 0x20, its angles
    uint8_t unk2C[4];
};
static_assert(sizeof(ClimbPolePoint) == 0x30);

// What EntityAC8::climbPole points to, 80 bytes on the Xbox.
struct ClimbPole
{
    Vec4 bounds;            // 0x00, the box round it
    Vec4 unk10;             // 0x10
    Vec4 topJumpGoal;       // 0x20, where a jump off its top heads for
    float radius;           // 0x30, how far from it the entity hangs
    float maxRoundAngle;    // 0x34, how far round it the entity goes, 0 for all the way
    int32_t staysOnOneSide; // 0x38, 0 when the entity goes round it, 1 when it stays on one side
    int32_t hasTopState;    // 0x3C, set, its top changes the state
    int32_t pointCount;     // 0x40, how many points points has
    uint8_t unk44[4];
    const ClimbPolePoint* points; // 0x48
    int32_t hasTopJumpGoal;       // 0x4C, set, topJumpGoal is there
};

// Goes from the first angles to the second the short way round, giving angles from 0 up to 2 pi.
void EulerAngles_LerpWrapped(const float* from, const float* to, float t, float* out); // 0x823694B0
// The position, angles and direction the fraction along the pole.
void Polyline_SampleAtFraction(const ClimbPole* pole, float fraction, Vec4* position, float* angles,
                               Vec4* direction); // 0x825101A0

const ObjectClass* EntityStateClimbPole_GetClass(); // 0x82454850
const ObjectClass* EntityStateIdle_GetClass();      // 0x821D49F8
const ObjectClass* EntityStateSkid_GetClass();      // 0x8246F1D8
const ObjectClass* EntityStateSlide_GetClass();     // 0x8246FAA0
const ObjectClass* EntityStateStand_GetClass();     // 0x8222E300
const ObjectClass* EntityStateTurn_GetClass();      // 0x82478058
