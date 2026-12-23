#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "libraries/havok.h"

// "Magnetic attract to action" (vtable 0x82115874, 112 bytes on the Xbox): pulls its bodies towards a point along the
// field of a loop of current around it.
class HavokActionMagnetic final : public HavokArrayAction
{
public:
    HavokActionMagnetic(const Vec4& position, const Vec4& direction, float radius, float strength, float speed,
                  float range); // inlined on the Xbox
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x82338018
    void ApplyAction(const HavokStepInfo* step) override;   // 0x82338088

    uint8_t unk24[0xC];
    Vec4 point;            // 0x30, the point
    Vec4 axis;             // 0x40, the loop's axis, a unit vector
    float loopRadius;      // 0x50, the loop's radius
    float strength;        // 0x54, scales the field
    float speed;           // 0x58, the speed it gives along the field
    float range;           // 0x5C, how far it reaches
    int32_t addsWeight;    // 0x60, set to add the bodies' weight rather than take it away
    int32_t skipsAxisSide; // 0x64, set to leave alone what is on the axis's side
};

// "JiggyBank" (vtable 0x82115808, 128 bytes on the Xbox): pulls its bodies in around an axis, each pushed off one of
// the others picked in turn.
class HavokActionJiggyBank final : public HavokArrayAction
{
public:
    HavokActionJiggyBank(const Vec4& axis, const Vec4& position); // inlined in the jiggy bank's objMsgId_Scene_Begin
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x82337888
    void ApplyAction(const HavokStepInfo* step) override;   // 0x823378F8

    uint8_t unk24[0xC];
    Vec4 axis;           // 0x30, the axis they go round
    Vec4 point;          // 0x40, the point they're drawn to
    float pull;          // 0x50, the pull a metre away; negative draws them in
    float range;         // 0x54, how far it reaches
    float pullPower;     // 0x58, the power of the distance the pull falls by
    float swirl;         // 0x5C, the push round the axis
    int32_t holdsWeight; // 0x60, set to hold their weight
    float push;          // 0x64, the push off the body pusherIndex is at, a metre away
    float pushPower;     // 0x68, the power of the distance that falls by
    int32_t pusherIndex; // 0x6C, that body, the next at each step
    float maxDistance;   // 0x70, past this distance they're kept from moving away
};

// Carlson's elliptic integrals with x at 0 and z at 1; error gets 1 to 3 for arguments out of range, or 0.
float Math_CarlsonEllipticRF(int32_t* error, float y); // 0x82338450
float Math_CarlsonEllipticRD(int32_t* error, float y); // 0x823386B8

// Takes the action out of its hkpWorld and its bodies out of it.
void EntityAvatarShowDownTownCrane_util(HavokArrayAction* action); // 0x823A9438
