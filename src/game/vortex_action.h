#pragma once

#include <cstddef>
#include <cstdint>

#include "libraries/havok.h"

// "BasketballHoop" (vtable 0x821155D8, 128 bytes on the Xbox): swirls its bodies with two upward forces a quarter turn
// apart, each at a point off the body's centre.
class BasketballHoopAction final : public HavokArrayAction
{
public:
    BasketballHoopAction(); // inlined on the Xbox
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x823357D0
    void ApplyAction(const HavokStepInfo* step) override;   // 0x82335840, BasketballHoopAction_ApplyVortexAction

    uint8_t unk24[0x40];
    float time;        // 0x64, the time so far, raised once for every body
    float forceOffset; // 0x68, how far from the centre the forces act
    float strength;    // 0x6C, how strong they are
    float period;      // 0x70, the time a radian takes
};

// "TtFloatAtHeight" (vtable 0x821156B8, 44 bytes on the Xbox): keeps its body floating at a height.
class HavokActionFloatAtHeight final : public HavokUnaryAction
{
public:
    HavokActionFloatAtHeight(void* body, float height, float distance, float speed, float inverseTime); // inlined on the Xbox
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x823367B0
    void ApplyAction(const HavokStepInfo* step) override;   // 0x823369A0, HavokActionFloatAtHeight_ApplyFloatAtHeightAction

    float height;            // 0x1C, the height
    float fullSpeedDistance; // 0x20, the distance off it that asks for the speed speed
    float speed;             // 0x24
    float inverseTime;       // 0x28, one over the time it takes to reach the speed
};

// Makes one on this thread's Havok heap, with a reference.
BasketballHoopAction* BasketballHoopAction_New();
HavokActionFloatAtHeight* HavokActionFloatAtHeight_New(void* body, float height, float distance, float speed, float inverseTime);
