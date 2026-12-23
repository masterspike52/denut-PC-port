#pragma once

#include <cstddef>
#include <cstdint>

#include "libraries/havok.h"

// "Lift" (vtable 0x82115838, 88 bytes on the Xbox): drives the prismatic constraint its bodies are on up and down,
// waiting at each end.
class HavokActionLift final : public HavokArrayAction
{
public:
    // The motor's strength and damping are taken in thousands.
    HavokActionLift(void* constraintData, float top, float bottom, float speedUp, float speedDown, float wait,
                  float strength, float damping, int32_t stopsAtEnds, int32_t state); // 0x82337CE8
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x82337C78
    void ApplyAction(const HavokStepInfo* step) override;   // 0x82337E58

    void* constraintData; // 0x24, the constraint data
    uint32_t phase;       // 0x28, 0 going down, 1 going up, 2 at the top and 3 at the bottom
    float height;         // 0x2C, how far up it is
    float waitLeft;       // 0x30, the wait left
    float top;            // 0x34, the top
    float bottom;         // 0x38, the bottom
    float speedUp;        // 0x3C, the speed up
    float speedDown;      // 0x40, and down
    float waitTime;       // 0x44, how long it waits at each end
    float motorStrength;  // 0x48, the motor's strength
    float motorDamping;   // 0x4C, and damping
    int32_t isRunning;    // 0x50, its time only runs while set
    int32_t stopsAtEnds;  // 0x54, set, it stays at the end it gets to
};
