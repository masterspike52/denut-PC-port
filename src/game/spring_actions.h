#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "game/worlds.h"
#include "libraries/havok.h"

// The collector HavokActionSpring casts its sphere with (vtable 0x8211565C): the closest hit on an entity with user
// data, but for the shape skippedShape of castingBody.
class SpringCastCollector final : public HavokClosestCdPointCollector
{
public:
    void AddCdPoint(const HavokCdPoint* point) override; // 0x82335E10

    uint32_t hitKey = 0xFFFFFFFFu; // 0x40, the hit's shape key
    void* castingBody = nullptr;   // 0x44, the body casting
    uint32_t skippedShape = 0;     // 0x48, what HavokEntity_GetPartForShapeKey gives for the shape skipped
};

// "Spring" (vtable 0x8211563C, 208 bytes on the Xbox): casts a sphere from a point of its body and pushes the body
// and what's hit apart, or pulls them together, by a damped spring.
class HavokActionSpring final : public HavokUnaryAction
{
public:
    HavokActionSpring(float share, float radius);           // 0x82336090
    ~HavokActionSpring() override;                          // 0x823361C0
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x82335DB0
    void ApplyAction(const HavokStepInfo* step) override;    // 0x823362E0

    // aabb is {min, max}, -1 to 1 without a body.
    void CalcPhantomAabb(Vec4* aabb); // 0x82336218

    uint8_t unk1C[4];
    Vec4 lastForce;          // 0x20, the last force on what it hit
    Vec4 direction;          // 0x30, the spring's direction, in the body's space
    Vec4 point;              // 0x40, its point, in the body's space
    float restLength;        // 0x50, its rest length
    float length;            // 0x54, its length
    float strength;          // 0x58, its strength
    float damping;           // 0x5C, its damping
    int32_t pushesWhenShort; // 0x60, while clear it acts only at its rest length or longer
    int32_t pullsWhenLong;   // 0x64, while clear only at its rest length or shorter
    int32_t isActive;        // 0x68, set while it acts
    float hitForceScale;     // 0x6C, scales the force on what it hits
    float radius;            // 0x70, the sphere's radius
    void* hitEntity;         // 0x74, the entity it last hit
    uint8_t unk78[8];
    Vec4 hitPoint;        // 0x80, the hit point
    Vec4 hitDirection;    // 0x90, its direction, back along the spring
    Vec4 closingVelocity; // 0xA0, how fast it closes
    uint8_t unkB0[0x10];
    uint32_t hitShapeKey; // 0xC0, the hit's shape key
    HavokAabbPhantom* phantom; // 0xC4
    uint32_t skippedShape; // 0xC8, the shape of the body it doesn't hit, for the collector's skippedShape
};

// The collector HavokActionVehicleSpring casts its ray with (vtable 0x821159CC): the closest hit on an entity.
class SpringRayCollector final : public HavokClosestRayHitCollector
{
public:
    void AddRayHit(const HavokCdBody* body, const HavokRayHit* hit) override; // 0x8233AAF0

    uint32_t hitKey = 0xFFFFFFFFu;         // 0x70, the hit's shape key
    HavokArray* carrierUserData = nullptr; // 0x74, the action's
};

// The vehicle spring block's "Spring" (vtable 0x821159AC, 208 bytes on the Xbox): as HavokActionSpring with a ray.
class HavokActionVehicleSpring final : public HavokUnaryAction
{
public:
    HavokActionVehicleSpring();                             // 0x8233AC30
    ~HavokActionVehicleSpring() override;                   // 0x8233AD58
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x8233AA90
    void ApplyAction(const HavokStepInfo* step) override;    // 0x8233AE70

    // aabb is {min, max}, -1 to 1 without a body.
    void CalcPhantomAabb(Vec4* aabb); // 0x8233ADD8

    uint8_t unk1C[4];
    Vec4 lastForce;           // 0x20, the last force
    Vec4 direction;           // 0x30, the spring's direction, in the body's space
    Vec4 point;               // 0x40, its point, in the body's space
    float restLength;         // 0x50, its rest length
    float length;             // 0x54, its length
    float strength;           // 0x58, its strength
    float damping;            // 0x5C, its damping
    float centreShare;        // 0x60, how much of the force acts at the body's centre; the rest acts at the point
    int32_t pushesWhenShort;  // 0x64, while clear it acts only at its rest length or longer
    int32_t pullsWhenLong;    // 0x68, while clear only at its rest length or shorter
    int32_t isActive;         // 0x6C, set while it acts
    int32_t skipsCentreForce; // 0x70, set to leave out the force at the centre
    void* hitEntity;          // 0x74, the entity it last hit
    uint8_t unk78[8];
    Vec4 hitPoint;        // 0x80, the hit point
    Vec4 hitDirection;    // 0x90, its direction, back along the spring
    Vec4 closingVelocity; // 0xA0, how fast it closes
    uint32_t hitShapeKey; // 0xB0, the hit's shape key
    HavokAabbPhantom* phantom;  // 0xB4
    HavokArray carrierUserData; // 0xB8, void* user data of the bodies the spring block puts it on
};
