#pragma once

#include "physics/jolt.h"
#include "physics/objects.h"

#include "game/collision_info.h"
#include "libraries/havok.h"

namespace physics
{
class ConstraintInstance;

enum MotionType : uint8_t
{
    kMotionDynamic = 1, // becomes a sphere's or a box's
    kMotionSphere = 2,
    kMotionStabilizedSphere = 3,
    kMotionBox = 4,
    kMotionStabilizedBox = 5,
    kMotionKeyframed = 6,
    kMotionFixed = 7,
    kMotionThinBox = 8,
    kMotionCharacter = 9,
};

// What an hkpMotion handle points to: a body's mass side. Its place and velocities are the body's.
struct Motion
{
    RigidBody* body;
    MotionType type;
    float inverseMass;
    Vec4 inverseInertia; // along the body's own axes, the only inertia Havok's motions keep

    float Mass() const { return inverseMass != 0.0f ? 1.0f / inverseMass : 0.0f; }
    void SetMass(float mass);
    void SetInertia(const Matrix44& inertia);
    void SetInverseInertia(const Matrix44& inverse);
    Matrix44 Inertia() const;
    bool IsMoving() const { return type != kMotionKeyframed && type != kMotionFixed; }
};

// hkpRigidBody. Its state is kept here; a Jolt body stands for it only while it's in a world.
class RigidBody final : public WorldObject
{
public:
    explicit RigidBody(const HavokRigidBodyCinfo& info);
    ~RigidBody() override;
    RigidBody* Clone() const;

    bool IsFixed() const { return motion.type == kMotionFixed; }
    bool IsKeyframed() const { return motion.type == kMotionKeyframed; }
    bool IsDynamic() const { return motion.IsMoving(); }

    void SetPose(const Vec4* position, const Vec4* rotation); // null keeps that one
    // These and the impulses don't wake it.
    void SetLinearVelocity(const Vec4& velocity);
    void SetAngularVelocity(const Vec4& velocity);
    void ApplyPointImpulse(const Vec4& impulse, const Vec4& point);
    void ApplyLinearImpulse(const Vec4& impulse);
    void ApplyAngularImpulse(const Vec4& impulse);
    void SetMass(float mass);
    void SetInertia(const Matrix44& inertia);
    void SetInverseInertia(const Matrix44& inverse);
    void SetCenterOfMass(const Vec4& centre); // in the body's space
    void SetMotionType(MotionType type);
    void ReplaceShape(const HavokShape* shape);
    void SetFilterInfo(uint32_t info);
    void SetQuality(uint16_t quality);
    void SetDamping(float linear, float angular);
    void SetNeverSleeps(bool never);
    void Activate();
    void Deactivate();
    bool IsActive() const;

    JPH::Vec3 PointVelocity(JPH::Vec3Arg point) const;
    JPH::Mat44 InverseInertiaWorld() const;
    Matrix44 TransformAt(float time) const; // before or after the last step

    // The world's side.
    void CreateJoltBody(World* into, bool activate);
    void DestroyJoltBody();
    void ReadBack(float before, float length); // the state after a step
    void FollowShape();                        // its shape or the shape's children may have changed

    Matrix44 transform;     // 0xE0, what its collidable's motion points to
    Vec4 centerOfMass0;     // 0x120, the centre of mass before the last step; w is that time
    Vec4 centerOfMass1;     // 0x130, and now; w is one over the step's length
    Vec4 rotation0;         // 0x140
    Vec4 rotation1;         // 0x150
    Vec4 centerOfMassLocal; // 0x160
    Vec4 deltaAngle{};      // 0x170
    float objectRadius = 0.0f;
    float linearDamping;
    float angularDamping;
    float friction;
    float restitution;
    float maxLinearVelocity;
    float maxAngularVelocity;
    float allowedPenetration;
    Vec4 linearVelocity;
    Vec4 angularVelocity;
    Motion motion;
    Motion savedMotion{};      // a keyframed or fixed body's moving one, when it had one
    uint16_t savedQuality = 0;
    bool hasSavedMotion = false;
    bool neverSleeps = false;
    uint8_t responseType;
    uint16_t contactCallbackDelay; // 0x96, 0xFFFF for no process callbacks
    HavokReferencedObject* breakOffListener = nullptr; // 0x8C
    std::vector<HavokCollisionListener*> collisionListeners; // null once removed, until compacted
    std::vector<ConstraintInstance*> constraints;
    std::vector<HavokAction*> actions;
    bool outsideWorld = false; // its box has left the world's

    JPH::Body* jolt = nullptr;

private:
    RigidBody(const RigidBody& from, uint32_t filterInfo);

    // What Jolt can't be told of until its step ends.
    enum Pending : uint32_t
    {
        kPendingPose = 1,
        kPendingShape = 2,
    };

    void PlaceMassCentre();
    void UpdateRadius();
    void UpdatePenetration();
    bool MustWait() const; // Jolt is stepping
    JPH::BodyInterface& Interface() const;
    void PushPose();
    void PushMass();
    void PushVelocity();
    void PushShape();
    void PushQuality();
    JPH::RefConst<JPH::Shape> PlacedShape();
    JPH::EMotionType JoltMotionType() const;
    bool ReducesManifolds() const;
    bool HasTriangles() const;

    JPH::RefConst<JPH::Shape> m_shape; // the one PlacedShape last placed
    uint32_t m_shapeRevision = 0;
    uint32_t m_pending = 0;
    bool m_moved = false; // in the last step
};

RigidBody* AsBody(void* entity);
const RigidBody* AsBody(const void* entity);
WorldObject* AsWorldObject(void* object);
Phantom* AsPhantom(void* phantom);
Motion* AsMotion(void* motion);

// The Jolt object layer of a filter info; fixed bodies are told apart so they get their own broadphase layer.
constexpr uint32_t kFixedLayerBit = 0x20;
inline JPH::ObjectLayer LayerOf(uint32_t filterInfo, bool fixed)
{
    return (filterInfo & ~kFixedLayerBit) | (fixed ? kFixedLayerBit : 0u);
}
} // namespace physics
