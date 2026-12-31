#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "libraries/havok.h"

// Small Havok actions of the game's own, each applied to one body or to a list of them.

// The blimp's (vtable 0x82115608, 80 bytes on the Xbox): holds its body up and pushes it about in a random direction.
class BlimpAction final : public HavokUnaryAction
{
public:
    BlimpAction();                                          // inlined in EntityAvatarBlimp_Init
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x82335BB8
    void ApplyAction(const HavokStepInfo* step) override;    // 0x82335C28

    float lift;          // 0x1C, the lift
    float timeSincePick; // 0x20, the time since targetPush was picked
    float pickInterval;  // 0x24, how long until the next
    uint8_t unk28[8];
    Vec4 push;       // 0x30, the push, closing on targetPush
    Vec4 targetPush; // 0x40, a random horizontal force
};

// "Door Spring" (vtable 0x82115688, 80 bytes on the Xbox): turns its body back to its hinge's middle.
class DoorSpringAction final : public HavokUnaryAction
{
public:
    DoorSpringAction(void* body, HavokReferencedObject* constraint, const Vec4& axis); // inlined in 0x822AF040
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x823367B0
    void ApplyAction(const HavokStepInfo* step) override;    // 0x82336810

    HavokReferencedObject* hinge; // 0x1C, the hinge
    float strength; // 0x20, its strength
    float damping;  // 0x24, its damping
    uint8_t unk28[8];
    Vec4 axis;             // 0x30, the hinge's axis
    float turnSpeed;       // 0x40, the turning speed, last step
    float torqueSize;      // 0x44, the torque's size, last step
    int32_t isTurningBack; // 0x48, set while it was turning back
};

// "Flower Spring" (vtable 0x8211572C, 80 bytes on the Xbox): set up as the door's, but its action does nothing.
class FlowerSpringAction final : public HavokUnaryAction
{
public:
    explicit FlowerSpringAction(void* body);                // inlined in 0x822AF040
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x823367B0
    void ApplyAction(const HavokStepInfo* step) override;    // 0x82337028

    float strength; // 0x1C, a strength
    float damping;  // 0x20, a damping
    uint8_t unk24[0xC];
    Vec4 startRotation; // 0x30, the body's first rotation
    float unk40;        // 0x40
    float unk44;        // 0x44
};

// "Gravity Modifier (ACTIVE)" (vtable 0x8211579C, 80 bytes on the Xbox): adds a multiple of its body's weight, which
// may swing between two values.
class GravityModifierAction final : public HavokUnaryAction
{
public:
    GravityModifierAction(void* body, float gravity);                       // 0x82337100
    GravityModifierAction(void* body, float low, float high, float period); // 0x82337188
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x82337090
    void ApplyAction(const HavokStepInfo* step) override;    // 0x82337270

    float gravityFactor;    // 0x1C, how many times the body's weight is added
    float period;           // 0x20, the time a swing takes, 0 for none
    float swingTime;        // 0x24, the time into it
    float lowFactor;        // 0x28, gravityFactor half way through a swing
    float highFactor;       // 0x2C, and at its start
    Vec4 forcePoint;        // 0x30, where the force acts with usesForcePoint set
    int32_t usesForcePoint; // 0x40, set to use forcePoint rather than the body's centre
    int32_t isActive;       // 0x44, set while it acts
};

// The hover (vtable 0x821157D0, 144 bytes on the Xbox): bobs its body and slows it towards a given velocity.
class HoverAction final : public HavokUnaryAction
{
public:
    HoverAction(void* body, void* owner);                   // 0x82337438
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x823367B0
    void ApplyAction(const HavokStepInfo* step) override;    // 0x82337548

    int32_t bobs;              // 0x1C, set to bob and hold the body's weight
    float lift;                // 0x20, what's added to the bob, in weights
    float bobSize;             // 0x24, the bob's size, in weights
    float bobRate;             // 0x28, bobs per second
    float horizontalSpeedKept; // 0x2C, how much of its horizontal speed is left after a 60th of a second
    float verticalSpeedKept;   // 0x30, of its vertical speed
    float turnSpeedKept;       // 0x34, and of its turning
    uint8_t unk38[8];
    Vec4 targetVelocity;        // 0x40, the velocity wanted
    Vec4 stepForce;             // 0x50, a force for one step
    Vec4 targetAngularVelocity; // 0x60, the angular velocity wanted
    void* owner;                // 0x70, its maker's own
    float bobPhase;             // 0x74, the bob's place, in bobs
    uint8_t unk78[8];
    Vec4 lastTargetVelocity;    // 0x80, targetVelocity at the last step
};

// "Rotate" (vtable 0x82115934, 48 bytes on the Xbox): keeps the motor of its bodies' hinge at a speed.
class RotateAction final : public HavokArrayAction
{
public:
    explicit RotateAction(HavokReferencedObject* hinge); // 0x823394E8, hkpVelocityConstraintMotor_ctor in the IDB
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x82339418
    void ApplyAction(const HavokStepInfo* step) override;    // 0x82339618

    HavokReferencedObject* hinge; // 0x24, the hinge's data
    float speed;                  // 0x28, the speed, for the action's maker to set
};

// "Vortex" (vtable 0x82115A24, 128 bytes on the Xbox): swirls whatever is near its owner round an axis.
class VortexAction final : public HavokArrayAction
{
public:
    VortexAction(void* owner, const Vec4& axis, float strength, float radius, float power, float inward,
                  void* world); // 0x8233BEF0
    ~VortexAction() override;   // 0x8233BE78
    static void operator delete(void* p, std::size_t size);
    void ApplyAction(const HavokStepInfo* step) override;    // 0x8233BFD8

    uint8_t unk24[0xC];
    Vec4 axis;        // 0x30, the axis
    float strength;   // 0x40, the force a metre away
    float radius;     // 0x44, how far it reaches
    float power;      // 0x48, the power of the distance the force goes by
    float inward;     // 0x4C, how much of it is inward
    Vec4 localBox[2]; // 0x50, the box it reaches, from its owner
    HavokAabbPhantom* phantom; // 0x70, over that box; what overlaps it is in the next step's list
    void* owner;   // 0x74, its owner's body, always in the list
};

// "Weight Platform" (vtable 0x82115A68, 96 bytes on the Xbox): springs its body back along an axis, less its weight.
class WeightPlatformAction final : public HavokUnaryAction
{
public:
    // Inlined in EntityAvatarWeightSwitch_HandleMessage.
    WeightPlatformAction(void* body, HavokReferencedObject* constraint, const Vec4& axis, float strength, float damping);
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x823367B0
    void ApplyAction(const HavokStepInfo* step) override;    // 0x8233C350

    HavokReferencedObject* constraint; // 0x1C, its prismatic constraint
    float strength; // 0x20, the spring's strength
    float damping;  // 0x24, its damping
    uint8_t unk28[8];
    Vec4 axis;         // 0x30, the axis
    float maxForce;    // 0x40, the most force
    float speed;       // 0x44, its speed along the axis, last step
    float offset;      // 0x48, its place along it, last step
    bool springActs;   // 0x4C, set while the spring acts
    float springForce; // 0x50, the spring's force, last step
};

// Wakes the body and applies the force to it at the point.
void HavokRigidBody_ApplyForceAtPoint(void* body, const Vec4* point, const Vec4* force, float deltaTime); // 0x8234ADF0
