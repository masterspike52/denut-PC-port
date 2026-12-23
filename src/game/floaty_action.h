#pragma once

#include <cstddef>
#include <cstdint>

#include "libraries/havok.h"

// "Floaty" (vtable 0x821156EC, 112 bytes on the Xbox): rocks its bodies with three forces that come and go.
class HavokActionFloaty final : public HavokArrayAction
{
public:
    HavokActionFloaty(float offset, float force, float period);  // 0x82336B90
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x82336B20
    void ApplyAction(const HavokStepInfo* step) override;    // 0x82336CA8

    float time;        // 0x50, its time
    float offsetZ;     // 0x54, how far along the body's z the forces act, 0 once made
    float strength;    // 0x58, the forces' strength, 0 once made
    float period;      // 0x5C, the time a radian of them takes, 1 once made
    float upPhase;     // 0x60, where each force starts, from the period asked for
    float acrossPhase; // 0x64
    float alongPhase;  // 0x68
};
