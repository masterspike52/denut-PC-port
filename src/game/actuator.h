#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "game/entity.h"
#include "libraries/havok.h"

// The actuator an entity's actuator holds (vtable 0x82115548, 0x150 bytes on the Xbox): an hkpUnaryAction springing its
// body towards targetPosition and targetRotation. While isHeld the body takes filter info 17 and phantom watches.
class Actuator final : public HavokUnaryAction
{
public:
    explicit Actuator(void* body);                  // 0x82334458, Actuator_Construct
    ~Actuator() override;                           // 0x82334610, Actuator_DeletingDtor
    static void operator delete(void* p, std::size_t size);
    void ApplyAction(const HavokStepInfo* step) override; // 0x82334888

    void Activate();      // 0x823346B0
    bool UpdatePhantom(); // 0x82335348
    void ApplyLinear(const HavokStepInfo* step);  // 0x82334B40
    void ApplyAngular(const HavokStepInfo* step); // 0x82334D78
    void Hold();    // inlined: the phantom goes in and the body takes filter info 17
    void Release(); // inlined: the phantom comes out and the body gets savedFilterInfo back

    uint8_t unk1C[4];
    Vec4 targetPosition;              // 0x20, the target position
    Vec4 targetVelocity;              // 0x30, the target linear velocity, with matchesTargetVelocity
    Vec4 lastForce;                   // 0x40, the last force applied
    Vec4 weight;                      // 0x50, the body's gravity times its mass, that step
    Vec4 velocity;                    // 0x60, the body's linear velocity, that step
    Vec4 forceScale;                  // 0x70, scales the force by axis; all 1 to start
    float linearDamping;              // 0x80, scales the linear damping
    float linearSmoothing;                      // 0x84
    float linearPeriod;               // 0x88, the linear period, at least two steps
    float inverseLinearPeriodSquared; // 0x8C, one over its square
    float inverseLinearPeriod;        // 0x90, one over it
    uint8_t unk94[0xC];
    Vec4 targetRotation;               // 0xA0, the target rotation
    Vec4 targetAngularVelocity;        // 0xB0, the target angular velocity, with matchesTargetVelocity
    Vec4 lastTorque;                   // 0xC0, the last torque applied
    Vec4 smoothedTorque;               // 0xD0, the smoothed torque lastTorque had taken off
    Vec4 angularVelocity;              // 0xE0, the body's angular velocity, that step
    float angularDamping;              // 0xF0, scales the angular damping
    float torqueSmoothing;             // 0xF4, how much of the new torque smoothedTorque takes in
    float angularPeriod;               // 0xF8, the angular period, at least two steps
    float inverseAngularPeriodSquared; // 0xFC, one over its square
    float inverseAngularPeriod;        // 0x100, one over it
    int32_t isActive;                  // 0x104, set while active
    int32_t matchesTargetVelocity;     // 0x108, damps towards targetVelocity and targetAngularVelocity, not to rest
    int32_t movesLinear;               // 0x10C, the linear spring runs
    int32_t movesAngular;              // 0x110, the angular spring runs
    int32_t isHeld;                    // 0x114, set while held
    int32_t neverHolds;                // 0x118, never holds
    uint32_t savedFilterInfo;      // 0x11C, the body's filter info from before it was held
    int32_t cancelsGravityWhenOff; // 0x120, while inactive, the body's gravity is cancelled
    bool wasPlaced;                // set once the body was put on its targets while held; the Xbox has none
    Vec4 halfExtents;          // 0x130, the body's half extents about its origin
    HavokAabbPhantom* phantom; // 0x140
};

// Gives the actuator new targets, starting from its body's velocities, and makes it active.
void Actuator_SetTargets(Actuator* actuator, const Vec4& position, const Vec4& rotation); // 0x82334750

class RigidBodyProbe; // 0x82115E60
struct Entity;

// The "RigidBodyPhysics" action an entity's probeAction holds (vtable 0x82115900, 44 bytes on the Xbox): each step it
// runs its probe on the body and applies the impulses the probe's lists hold.
class HavokActionRigidBodyPhysics final : public HavokUnaryAction
{
public:
    HavokActionRigidBodyPhysics(RigidBodyProbe* probe, void* body); // inlined in Entity_StartProbe
    ~HavokActionRigidBodyPhysics() override;                        // 0x823390B8
    static void operator delete(void* p, std::size_t size);
    void ApplyAction(const HavokStepInfo* step) override; // 0x82339128, HavokActionRigidBodyPhysics_ApplyRigidBodyPhysicsAction

    RigidBodyProbe* probe; // 0x1C, the probe
    int32_t unk20;         // 0x20
    int32_t isRunning;     // 0x24, set while it runs
    int32_t probeFlags;    // 0x28, the flags the probe's GatherForces gets; -1, all of them
};

// The applyForce, applyTorque and applyAngularImpulse the game's actions share: the body is activated, then its
// motion takes the force, torque or impulse.
void HavokRigidBody_ApplyForce(void* body, float deltaTime, const Vec4* force);  // 0x82256130
void HavokRigidBody_ApplyTorque(void* body, float deltaTime, const Vec4* torque); // 0x82257300
void HavokRigidBody_ApplyAngularImpulse(void* body, const Vec4* impulse);                 // 0x82335580
// With a probe and a body in a world (not of motion type 7), gives the entity a HavokActionRigidBodyPhysics.
void Entity_StartProbe(Entity* entity, void* body); // 0x822AD790, the Xbox passes &entity->probe
void Entity_StartProbe(struct MovingPart* entry, void* body); // likewise its probe
// Makes the entity's probe a BoxBodyProbe or SphereBodyProbe sized to the body; the Xbox passes &entity->probe.
void Entity_MakeProbe(Entity* entity, void* body, bool unk, uint32_t unk2); // 0x822AD410
void Entity_MakeProbe(struct MovingPart* entry, void* body, bool unk, uint32_t dragLevel); // likewise its probe
// The body's shape's box with no transform, w 0 in both corners.
void HavokRigidBody_GetShapeBox(void* body, Vec4* min, Vec4* max); // 0x821C1CC8
// Sets its probe's unk104 to its totalVolume times scale (0 to 0.9), then probeShareVolume and probeVolumeShare.
void Entity_SetProbeVolumeShare(Entity* entity, float scale); // 0x822ACEB0

// The x, y and z axes, set by static initializers.
extern Vec4 g_axisX;
extern Vec4 g_axisY;
extern Vec4 g_axisZ;
// The box of the half extents turned by the transform's rows 0 to 2, grown by tolerance, about its r[3]; out is
// {min, max}.
void Matrix44_GetBoxAabb(const Matrix44* transform, const Vec4* halfExtents, float tolerance,
                                Vec4* out); // 0x823343C8
// The turn from current to target, as an axis times an angle; the angle is at most the step's length times
// g_maxTurnRate.
Vec4 Actuator_GetLimitedTurn(const Vec4& current, const Vec4& target,
                                       const HavokStepInfo* step); // 0x82335100

extern float g_maxActuatorTorque; // 0x82D9A16C, 6e8: the torque past which the body is held, and smoothedTorque's most
extern float g_maxTurnRate;       // 0x82D9A170, 26.179939: the most the helper turns per second
