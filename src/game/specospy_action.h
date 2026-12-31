#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "game/entity.h"

// The 176 bytes the Spec-O-Spy's action copies to its specospyParams.
struct SpecospyParams
{
    float forwardForce;            // 0x00, at full throttle; all forces are times the mass with scalesByMass
    float sideForce;               // 0x04, sideways
    float upForce;                 // 0x08, up
    float worldUpForce;            // 0x0C, and along the world's y for the action's worldLift
    int32_t liftsAlongWorldUp;     // 0x10, set, upForce is along the world's y
    int32_t strafesAlongWorldUp;   // 0x14, set, so is sideForce
    int32_t yawsAroundWorldUp;     // 0x18, set, it yaws round the world's y
    int32_t pitchesAroundWorldX;   // 0x1C, set, it pitches round the world's x
    int32_t levelsOnlyUnsteered;   // 0x20, set, it only levels while it isn't steered
    float yawTorque;               // 0x24, the yaw torque
    float pitchTorque;             // 0x28, the pitch torque
    float bankTorque;              // 0x2C, the roll torque that goes with a yaw
    float levelTorque;             // 0x30, the levelling torque
    float rollTorque;              // 0x34, the roll torque
    float worldYawTorque;          // 0x38, the torque round the world's y for the action's worldYaw
    float linearDrag;              // 0x3C, the linear drag
    float quadraticDrag;           // 0x40, the quadratic drag
    float keptSideSpeed;           // 0x44, how much of its sideways speed is left after a 60th of a second
    float coastBraking;            // 0x48, how much of its forward speed goes in one without throttle
    float fastSpin;                // 0x4C, the spin from which keptFastSpin replaces keptSpin
    float keptSpin;                // 0x50, how much of its spin is left after a 60th of a second, 0 to leave it
    float keptFastSpin;            // 0x54
    float inertia;                 // 0x58, the inertia's diagonal, 0 for the body's own
    float weightsHeld;             // 0x5C, how many times its weight holds it up
    float keptVerticalSpeed;       // 0x60, as keptSideSpeed for the y of its sideways speed
    int32_t scalesByMass;          // 0x64, set to scale the forces by its mass
    int32_t pitchesByVelocity;     // 0x68, set to pitch by velocity rather than torque
    int32_t yawsByVelocity;        // 0x6C, set to yaw so
    int32_t banksByVelocity;       // 0x70, set to roll so
    float keptPitchSpeed;          // 0x74, how much of those three is left after a 60th of a second
    float keptYawSpeed;            // 0x78
    float keptBankSpeed;           // 0x7C
    int32_t dragsQuadraticallyInY; // 0x80, set for quadratic drag along y while the rest is linear
    float stillSpeed;              // 0x84, the speed under which the action's stillness rises
    float stillSpin;               // 0x88, and the spin
    float bobRate;                 // 0x8C, bobs per second
    float stillnessRiseRate;       // 0x90, how fast stillness rises
    float stillnessFallRate;       // 0x94, and falls
    float bobSize;                 // 0x98, the bob's size, in weights
    int32_t hoversOnlyOutOfWater;  // 0x9C, set to hold it up only out of the water
    int32_t ignoresWater;          // 0xA0, set to ignore water
    float floatRadius;             // 0xA4, the radius of the ball it floats as
    float floatMass;               // 0xA8, the mass it floats with, 0 not to
    int32_t floatsByCentre;        // 0xAC, set to float it by its centre
};
static_assert(sizeof(SpecospyParams) == 0xB0);

// The Spec-O-Spy's action (vtable 0x8211598C), 480 bytes on the Xbox.
class SpecospyAction final : public SpecospyActionBase
{
public:
    SpecospyAction(void* body, GameWorld* world);           // 0x82339708
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x823367B0
    void ApplyAction(const HavokStepInfo* step) override;    // 0x82339998

private:
    const SpecospyParams& Params() const; // specospyParams
    void UpdateSubmergedVolume();         // 0x8233A8C8
};
void SpecospyParams_InitDefaults(void* params); // 0x82339858, leaves ignoresWater as it is
