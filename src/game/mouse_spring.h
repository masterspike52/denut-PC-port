#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "libraries/havok.h"

struct HavokArray;

// havokActionMouseSpring (vtable 0x82115894), 96 bytes on the Xbox: pulls a point of its body toward target.
struct HavokActionMouseSpring final : public HavokUnaryAction
{
    explicit HavokActionMouseSpring(void* body); // 0x82338950
    // Takes the shape key nearest goal into shapeKey when the body is in a world.
    HavokActionMouseSpring(const Vec4* point, const Vec4* goal, void* body); // 0x823389F0
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x823367B0
    void ApplyAction(const HavokStepInfo* step) override;    // 0x82338C80
    // A copy for the one entity, or null for more of them or any phantoms.
    HavokReferencedObject* Clone(const HavokArray* entities, const HavokArray* phantoms) override; // 0x82338FA0

    Vec4 localPoint;       // 0x20, the point, in the body's space
    Vec4 target;           // 0x30, where it's pulled to
    float damping;         // 0x40, how much of the point's speed each impulse takes away
    float elasticity;      // 0x44, how much of the way to target it aims to go in a step
    float maxAcceleration; // 0x48, the most acceleration
    float keptSpeed;       // 0x4C, how much of the body's speed each step keeps
    int32_t shapeKey;      // 0x50, a shape key, -1 for none
};
