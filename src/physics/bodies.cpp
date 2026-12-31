#include "physics/bodies.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

#include "physics/break_off.h"
#include "physics/constraints.h"
#include "physics/shapes.h"
#include "physics/world.h"

#pragma warning(push, 0)
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/Shape/EmptyShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#pragma warning(pop)

using physics::FromJolt;
using physics::FromJoltQuat;
using physics::ToJolt;
using physics::ToJoltQuat;

namespace
{
constexpr uint8_t kResponseSimple = 1;
constexpr uint8_t kNeverDeactivates = 1;
constexpr uint16_t kNoCallbacks = 0xFFFF;
constexpr uint16_t kQualityFixed = 1;
constexpr uint16_t kQualityKeyframed = 2;
constexpr uint16_t kQualityDebris = 3;
constexpr uint16_t kQualityMoving = 4;
constexpr uint16_t kQualityCritical = 5;
constexpr uint16_t kQualityBullet = 6;
constexpr uint16_t kQualityCharacter = 8;
constexpr uint16_t kQualityReporting = 9; // keyframed, and told of what it touches that can't move
constexpr float kSphereRatio = 0.8f;      // inertias closer than that make a sphere's motion
constexpr float kKeyframedMaxVelocity = 1000000.0f;
constexpr float kLeastTurn = 0.00000011920929f;

Vec4 Placed(const Vec4& v, float w)
{
    return Vec4{v.x, v.y, v.z, w};
}

float Inverse(float value)
{
    return value > 0.0f ? 1.0f / value : 0.0f;
}

Matrix44 Diagonal(float x, float y, float z)
{
    Matrix44 out{};
    out.r[0].x = x;
    out.r[1].y = y;
    out.r[2].z = z;
    out.r[3].w = 1.0f;
    return out;
}

// The matrix of a diagonal one along the body's axes, in the world.
JPH::Mat44 InWorld(const Matrix44& transform, JPH::Vec3Arg diagonal)
{
    const JPH::Mat44 rotation = ToJolt(transform).GetRotation();
    return rotation.Multiply3x3(JPH::Mat44::sScale(diagonal)).Multiply3x3RightTransposed(rotation);
}

// Whether a motion of the type keeps one inertia for every axis.
bool IsRound(physics::MotionType type)
{
    return type == physics::kMotionSphere || type == physics::kMotionStabilizedSphere ||
           type == physics::kMotionCharacter;
}

bool IsList(const HavokShape* shape)
{
    if (shape && shape->type == kShapeMoppTree)
        shape = static_cast<const physics::MoppTreeShape*>(shape)->collection;
    return shape && shape->type == kShapeList;
}

// The motion's own body when the handle is to the motion it moves by, else null: a stored one changes by itself.
physics::RigidBody* MovedBy(void* motion)
{
    physics::Motion* const own = physics::AsMotion(motion);
    return own == &own->body->motion ? own->body : nullptr;
}
} // namespace

namespace physics
{
RigidBody* AsBody(void* entity)
{
    return static_cast<RigidBody*>(entity);
}

const RigidBody* AsBody(const void* entity)
{
    return static_cast<const RigidBody*>(entity);
}

WorldObject* AsWorldObject(void* object)
{
    return static_cast<WorldObject*>(object);
}

Motion* AsMotion(void* motion)
{
    return static_cast<Motion*>(motion);
}

const Collidable* RootOf(const HavokCdBody* body)
{
    while (body->parent)
        body = body->parent;
    return static_cast<const Collidable*>(body);
}

WorldObject::WorldObject(const HavokShape* shape, OwnerType type, uint32_t filterInfo)
{
    referenceCount = 1;
    collidable.shape = nullptr;
    collidable.key = kNoKey;
    collidable.transform = nullptr;
    collidable.parent = nullptr;
    collidable.owner = this;
    collidable.filterInfo = filterInfo;
    collidable.quality = 0;
    collidable.ownerType = type;
    SetShape(shape);
}

WorldObject::~WorldObject()
{
    SetShape(nullptr);
}

void WorldObject::SetShape(const HavokShape* shape)
{
    if (shape)
        hkReferencedObject_addReference(const_cast<HavokShape*>(shape));
    if (collidable.shape)
        hkReferencedObject_removeReference(const_cast<HavokShape*>(collidable.shape));
    collidable.shape = shape;
}

const Property* WorldObject::FindProperty(uint32_t key) const
{
    const auto it = std::find_if(properties.begin(), properties.end(), [key](const Property& p) { return p.key == key; });
    return it == properties.end() ? nullptr : &*it;
}

void Motion::SetMass(float mass)
{
    if (IsMoving())
        inverseMass = Inverse(mass);
}

void Motion::SetInertia(const Matrix44& inertia)
{
    if (!IsMoving())
        return;
    const float x = inertia.r[0].x;
    const float y = inertia.r[1].y;
    const float z = inertia.r[2].z;
    if (IsRound(type))
    {
        const float inverse = Inverse(std::max({x, y, z}));
        inverseInertia = Vec4{inverse, inverse, inverse, 0.0f};
    }
    else
    {
        inverseInertia = Vec4{Inverse(x), Inverse(y), Inverse(z), 0.0f};
    }
}

void Motion::SetInverseInertia(const Matrix44& inverse)
{
    if (!IsMoving())
        return;
    const float x = inverse.r[0].x;
    const float y = inverse.r[1].y;
    const float z = inverse.r[2].z;
    if (IsRound(type))
    {
        const float least = std::min({x, y, z});
        inverseInertia = Vec4{least, least, least, 0.0f};
    }
    else
    {
        inverseInertia = Vec4{x, y, z, 0.0f};
    }
}

Matrix44 Motion::Inertia() const
{
    return Diagonal(Inverse(inverseInertia.x), Inverse(inverseInertia.y), Inverse(inverseInertia.z));
}

RigidBody::RigidBody(const HavokRigidBodyCinfo& info)
    : WorldObject(AsShape(info.shape), OwnerType::kEntity, info.collisionFilterInfo),
      transform(Matrix44_RotationQuaternion(info.rotation)), centerOfMass0{}, centerOfMass1{}, rotation0(info.rotation),
      rotation1(info.rotation), centerOfMassLocal{}, linearDamping(info.materialAndLimits[0]), angularDamping(info.materialAndLimits[1]),
      friction(info.materialAndLimits[2]), restitution(info.materialAndLimits[3]), maxLinearVelocity(info.materialAndLimits[4]),
      maxAngularVelocity(info.materialAndLimits[5]), allowedPenetration(info.materialAndLimits[6]), linearVelocity{}, angularVelocity{},
      motion{this, static_cast<MotionType>(info.motionType), 0.0f, {}}, neverSleeps(info.deactivationTypes[0] == kNeverDeactivates),
      responseType(info.responseType[0]), contactCallbackDelay(info.contactCallbackDelay)
{
    collidable.transform = &transform;
    transform.r[3] = Placed(info.position, 1.0f);

    if (motion.type == kMotionDynamic)
    {
        const auto [least, most] =
            std::minmax({info.inertiaTensor[0].x, info.inertiaTensor[1].y, info.inertiaTensor[2].z});
        motion.type = least > most * kSphereRatio ? kMotionSphere : kMotionBox;
    }
    if (IsDynamic())
    {
        motion.SetMass(info.mass);
        motion.SetInertia(Matrix44{{info.inertiaTensor[0], info.inertiaTensor[1], info.inertiaTensor[2], Vec4{}}});
        centerOfMassLocal = Placed(info.centerOfMass, 0.0f);
    }
    if (!IsFixed())
    {
        linearVelocity = info.linearVelocity;
        angularVelocity = info.angularVelocity;
    }

    if (info.quality)
        collidable.quality = static_cast<uint8_t>(info.quality);
    else
        collidable.quality = IsFixed() ? kQualityFixed : IsKeyframed() ? kQualityKeyframed : kQualityDebris;

    PlaceMassCentre();
    UpdateRadius();
    if (allowedPenetration < 0.0f)
        UpdatePenetration();
}

RigidBody::RigidBody(const RigidBody& from, uint32_t filterInfo)
    : WorldObject(from.collidable.shape, OwnerType::kEntity, filterInfo), transform(from.transform),
      centerOfMass0(from.centerOfMass0), centerOfMass1(from.centerOfMass1), rotation0(from.rotation0),
      rotation1(from.rotation1), centerOfMassLocal(from.centerOfMassLocal), deltaAngle(from.deltaAngle),
      objectRadius(from.objectRadius), linearDamping(from.linearDamping), angularDamping(from.angularDamping),
      friction(from.friction), restitution(from.restitution), maxLinearVelocity(from.maxLinearVelocity),
      maxAngularVelocity(from.maxAngularVelocity), allowedPenetration(from.allowedPenetration),
      linearVelocity(from.linearVelocity), angularVelocity(from.angularVelocity), motion(from.motion),
      savedMotion(from.savedMotion), savedQuality(from.savedQuality), hasSavedMotion(from.hasSavedMotion),
      neverSleeps(from.neverSleeps), responseType(from.responseType), contactCallbackDelay(from.contactCallbackDelay)
{
    collidable.transform = &transform;
    collidable.quality = from.collidable.quality;
    userData = from.userData;
    name = from.name;
    properties = from.properties;
    motion.body = this;
    savedMotion.body = this;
}

RigidBody::~RigidBody()
{
    DestroyJoltBody();
    if (breakOffListener)
        static_cast<BreakOffListener*>(breakOffListener)->util->EntityRemoved(this);
}

RigidBody* RigidBody::Clone() const
{
    auto* const copy = new RigidBody(*this, collidable.filterInfo);
    copy->memSizeAndFlags = sizeof(RigidBody);
    return copy;
}

bool RigidBody::MustWait() const
{
    return jolt && world->IsUpdating();
}

JPH::BodyInterface& RigidBody::Interface() const
{
    return world->Jolt().GetBodyInterface();
}

void RigidBody::PlaceMassCentre()
{
    const JPH::Vec3 centre = ToJolt(transform) * ToJolt(centerOfMassLocal);
    centerOfMass0 = FromJolt(centre, centerOfMass0.w);
    centerOfMass1 = FromJolt(centre, centerOfMass1.w);
}

void RigidBody::UpdateRadius()
{
    objectRadius = 0.0f;
    if (!collidable.shape)
        return;
    Vec4 box[2];
    ShapeBox(collidable.shape, *Matrix4_GetIdentity(), 0.0f, box);
    const JPH::Vec3 low = ToJolt(box[0]);
    const JPH::Vec3 high = ToJolt(box[1]);
    objectRadius = (high - low).Length() * 0.5f + ((low + high) * 0.5f - ToJolt(centerOfMassLocal)).Length();
}

void RigidBody::UpdatePenetration()
{
    constexpr float kLarge = 0.5f;
    if (IsFixed() || !collidable.shape)
    {
        allowedPenetration = FLT_MAX;
        return;
    }
    Vec4 box[2];
    ShapeBox(collidable.shape, *Matrix4_GetIdentity(), 0.0f, box);
    const float least = (ToJolt(box[1]) - ToJolt(box[0])).ReduceMin();
    allowedPenetration = least >= kLarge ? 0.1f : least * 0.2f;
}

void RigidBody::SetPose(const Vec4* position, const Vec4* rotation)
{
    const Vec4 place = position ? Placed(*position, 1.0f) : transform.r[3];
    if (rotation)
    {
        rotation1 = FromJoltQuat(ToJoltQuat(*rotation));
        transform = FromJolt(JPH::Mat44::sRotation(ToJoltQuat(rotation1)));
    }
    rotation0 = rotation1;
    transform.r[3] = place;
    deltaAngle = Vec4{};
    centerOfMass1.w = 0.0f;
    PlaceMassCentre();
    PushPose();
    if (jolt && !IsActive())
        Activate();
}

void RigidBody::SetLinearVelocity(const Vec4& velocity)
{
    linearVelocity = velocity;
    PushVelocity();
}

void RigidBody::SetAngularVelocity(const Vec4& velocity)
{
    angularVelocity = velocity;
    PushVelocity();
}

void RigidBody::ApplyPointImpulse(const Vec4& impulse, const Vec4& point)
{
    if (!IsDynamic())
        return;
    const JPH::Vec3 arm = ToJolt(point) - ToJolt(centerOfMass1);
    ApplyLinearImpulse(impulse);
    ApplyAngularImpulse(FromJolt(arm.Cross(ToJolt(impulse))));
}

void RigidBody::ApplyLinearImpulse(const Vec4& impulse)
{
    if (!IsDynamic())
        return;
    // The step has gone on from what is kept here.
    const JPH::Vec3 velocity = MustWait() && IsActive() ? jolt->GetLinearVelocity() : ToJolt(linearVelocity);
    SetLinearVelocity(FromJolt(velocity + ToJolt(impulse) * motion.inverseMass));
}

void RigidBody::ApplyAngularImpulse(const Vec4& impulse)
{
    if (!IsDynamic())
        return;
    const JPH::Vec3 velocity = MustWait() && IsActive() ? jolt->GetAngularVelocity() : ToJolt(angularVelocity);
    SetAngularVelocity(FromJolt(velocity + InverseInertiaWorld().Multiply3x3(ToJolt(impulse))));
}

void RigidBody::SetMass(float mass)
{
    motion.SetMass(mass);
    PushMass();
}

void RigidBody::SetInertia(const Matrix44& inertia)
{
    motion.SetInertia(inertia);
    PushMass();
}

void RigidBody::SetInverseInertia(const Matrix44& inverse)
{
    motion.SetInverseInertia(inverse);
    PushMass();
}

void RigidBody::SetCenterOfMass(const Vec4& centre)
{
    const JPH::Vec3 moved =
        ToJolt(transform).Multiply3x3(ToJolt(centre) - ToJolt(centerOfMassLocal));
    centerOfMassLocal = Placed(centre, 0.0f);
    centerOfMass0 = FromJolt(ToJolt(centerOfMass0) + moved, centerOfMass0.w);
    centerOfMass1 = FromJolt(ToJolt(centerOfMass1) + moved, centerOfMass1.w);
    UpdateRadius();
    if (!jolt)
        return;
    PushShape();
    const auto rebuild = [this] {
        for (ConstraintInstance* const constraint : std::vector(constraints))
            constraint->Rebuild();
    };
    if (MustWait())
        world->Queue(this, rebuild);
    else
        rebuild();
}

void RigidBody::SetMotionType(MotionType type)
{
    if (type == motion.type)
        return;
    const bool wasMoving = IsDynamic();
    if (type == kMotionFixed || type == kMotionKeyframed)
    {
        if (wasMoving)
        {
            savedMotion = motion;
            savedQuality = collidable.quality;
            hasSavedMotion = true;
        }
        motion = Motion{this, type, 0.0f, {}};
        collidable.quality = type == kMotionFixed ? kQualityFixed : kQualityKeyframed;
        if (type == kMotionFixed)
        {
            linearVelocity = Vec4{};
            angularVelocity = Vec4{};
            deltaAngle = Vec4{};
            rotation0 = rotation1;
            centerOfMass0 = Placed(centerOfMass1, centerOfMass0.w);
            m_moved = false;
        }
    }
    else
    {
        if (!wasMoving)
        {
            if (!hasSavedMotion)
                return;
            motion = savedMotion;
            collidable.quality = savedQuality;
            hasSavedMotion = false;
        }
        if (type != kMotionDynamic && type != motion.type)
        {
            const Matrix44 inertia = motion.Inertia();
            motion.type = type;
            motion.SetInertia(inertia);
        }
    }

    if (jolt)
    {
        const JPH::BodyID id = jolt->GetID();
        if (wasMoving != IsDynamic() && collidable.shape && collidable.shape->MovingDiffers())
            PushShape();
        Interface().SetMotionType(id, JoltMotionType(), JPH::EActivation::DontActivate);
        Interface().SetObjectLayer(id, LayerOf(collidable.filterInfo, IsFixed()));
        PushMass();
        PushQuality();
        PushVelocity();
    }
    if (world)
        world->FilterChanged(this);
}

void RigidBody::ReplaceShape(const HavokShape* shape)
{
    SetShape(shape);
    UpdateRadius();
    if (allowedPenetration != FLT_MAX)
        UpdatePenetration();
    PushShape();
}

void RigidBody::SetFilterInfo(uint32_t info)
{
    collidable.filterInfo = info;
    if (!jolt)
        return;
    const auto push = [this] {
        if (jolt)
            Interface().SetObjectLayer(jolt->GetID(), LayerOf(collidable.filterInfo, IsFixed()));
    };
    if (MustWait())
        world->Queue(this, push);
    else
        push();
}

void RigidBody::SetQuality(uint16_t quality)
{
    collidable.quality = quality;
    if (MustWait())
        world->Queue(this, [this] { PushQuality(); });
    else
        PushQuality();
}

void RigidBody::SetDamping(float linear, float angular)
{
    linearDamping = linear;
    angularDamping = angular;
    PushMass();
}

void RigidBody::SetNeverSleeps(bool never)
{
    neverSleeps = never;
    if (jolt)
        jolt->SetAllowSleeping(!never);
}

void RigidBody::Activate()
{
    if (!jolt || IsFixed())
        return;
    if (MustWait())
    {
        world->Queue(this, [this] { Activate(); });
        return;
    }
    const bool wasActive = IsActive();
    Interface().ActivateBody(jolt->GetID());
    if (!wasActive)
        PushVelocity();
    m_moved = true;
}

void RigidBody::Deactivate()
{
    if (!IsActive())
        return;
    if (MustWait())
    {
        world->Queue(this, [this] { Deactivate(); });
        return;
    }
    Interface().DeactivateBody(jolt->GetID());
    linearVelocity = Vec4{};
    angularVelocity = Vec4{};
}

bool RigidBody::IsActive() const
{
    return jolt && jolt->IsActive();
}

JPH::Vec3 RigidBody::PointVelocity(JPH::Vec3Arg point) const
{
    return ToJolt(linearVelocity) + ToJolt(angularVelocity).Cross(point - ToJolt(centerOfMass1));
}

JPH::Mat44 RigidBody::InverseInertiaWorld() const
{
    return InWorld(transform, ToJolt(motion.inverseInertia));
}

Matrix44 RigidBody::TransformAt(float time) const
{
    // A frame ends with a step, and in between them a float's time is too coarse at high frame rates.
    const bool stepped = centerOfMass1.w > 0.0f && time > centerOfMass0.w;
    const JPH::Vec3 centre = ToJolt(stepped ? centerOfMass1 : centerOfMass0);
    const JPH::Quat turn = ToJoltQuat(stepped ? rotation1 : rotation0).Normalized();
    return FromJolt(JPH::Mat44::sRotationTranslation(turn, centre - turn * ToJolt(centerOfMassLocal)));
}

JPH::EMotionType RigidBody::JoltMotionType() const
{
    if (IsFixed())
        return JPH::EMotionType::Static;
    return IsKeyframed() ? JPH::EMotionType::Kinematic : JPH::EMotionType::Dynamic;
}

// Each part of a list is one the game tells apart, so contacts with it stay by part.
bool RigidBody::ReducesManifolds() const
{
    return !IsList(collidable.shape);
}

// What slides over triangles must not catch on the edges between them, which Havok's welding sees to.
bool RigidBody::HasTriangles() const
{
    const ExtendedMeshShape* const mesh = MeshOf(collidable.shape);
    return mesh && !mesh->triangles.empty();
}

JPH::RefConst<JPH::Shape> RigidBody::PlacedShape()
{
    if (!collidable.shape)
    {
        m_shape = nullptr;
        return new JPH::EmptyShape(ToJolt(centerOfMassLocal));
    }
    m_shapeRevision = collidable.shape->Revision();
    m_shape = collidable.shape->Jolt(IsDynamic());
    return new JPH::OffsetCenterOfMassShape(m_shape, ToJolt(centerOfMassLocal) - m_shape->GetCenterOfMass());
}

void RigidBody::CreateJoltBody(World* into, bool activate)
{
    JPH::BodyCreationSettings settings;
    settings.SetShape(PlacedShape());
    settings.mPosition = ToJolt(transform.r[3]);
    settings.mRotation = ToJoltQuat(rotation1);
    settings.mUserData = reinterpret_cast<uintptr_t>(this);
    settings.mObjectLayer = LayerOf(collidable.filterInfo, IsFixed());
    settings.mMotionType = JoltMotionType();
    settings.mAllowDynamicOrKinematic = true;
    settings.mAllowSleeping = !neverSleeps;
    settings.mUseManifoldReduction = ReducesManifolds();
    settings.mEnhancedInternalEdgeRemoval = HasTriangles();
    settings.mFriction = friction;
    settings.mRestitution = restitution;
    settings.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
    settings.mMassPropertiesOverride.mMass = 1.0f; // PushMass gives the real ones
    settings.mMassPropertiesOverride.mInertia = JPH::Mat44::sIdentity();

    JPH::BodyInterface& bodyInterface = into->Jolt().GetBodyInterface();
    jolt = bodyInterface.CreateBody(settings);
    if (!jolt)
        return;
    PushMass();
    PushQuality();
    const bool active = activate && !IsFixed();
    bodyInterface.AddBody(jolt->GetID(), active ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
    PushVelocity();
    m_moved = active;
    m_pending = 0;
}

void RigidBody::DestroyJoltBody()
{
    if (!jolt)
        return;
    const JPH::BodyID id = jolt->GetID();
    Interface().RemoveBody(id);
    Interface().DestroyBody(id);
    jolt = nullptr;
    m_pending = 0;
}

void RigidBody::ReadBack(float before, float length)
{
    if (!jolt || IsFixed())
        return;
    const bool active = jolt->IsActive();
    const bool moved = active || m_moved;
    m_moved = active;
    centerOfMass0 = Placed(centerOfMass1, before);
    centerOfMass1.w = 1.0f / length;
    rotation0 = rotation1;
    deltaAngle = Vec4{};
    if (!moved)
        return;

    linearVelocity = FromJolt(jolt->GetLinearVelocity());
    angularVelocity = FromJolt(jolt->GetAngularVelocity());
    if (m_pending & kPendingPose)
        return; // it was put elsewhere meanwhile
    const JPH::Quat rotation = jolt->GetRotation();
    transform = FromJolt(JPH::Mat44::sRotationTranslation(rotation, jolt->GetPosition()));
    centerOfMass1 = FromJolt(ToJolt(transform) * ToJolt(centerOfMassLocal), centerOfMass1.w);
    JPH::Vec3 axis;
    float angle;
    (rotation * ToJoltQuat(rotation0).Conjugated()).Normalized().GetAxisAngle(axis, angle);
    deltaAngle = FromJolt(axis * angle);
    rotation1 = FromJoltQuat(rotation);
}

void RigidBody::FollowShape()
{
    const HavokShape* const shape = collidable.shape;
    if (!jolt || !shape || shape->Revision() == m_shapeRevision)
        return;
    if (shape->Jolt(IsDynamic()) != m_shape.GetPtr())
    {
        PushShape();
        return;
    }
    m_shapeRevision = shape->Revision();
    Interface().InvalidateContactCache(jolt->GetID());
}

void RigidBody::PushPose()
{
    if (!jolt)
        return;
    if (MustWait())
    {
        if (!(m_pending & kPendingPose))
            world->Queue(this, [this] { PushPose(); });
        m_pending |= kPendingPose;
        return;
    }
    m_pending &= ~kPendingPose;
    Interface().SetPositionAndRotation(jolt->GetID(), ToJolt(transform.r[3]), ToJoltQuat(rotation1),
                                       JPH::EActivation::DontActivate);
    world->BodyMoved(this);
}

void RigidBody::PushMass()
{
    if (!jolt)
        return;
    JPH::MotionProperties* const properties_ = jolt->GetMotionPropertiesUnchecked();
    properties_->SetInverseMass(motion.inverseMass);
    properties_->SetInverseInertia(ToJolt(motion.inverseInertia), JPH::Quat::sIdentity());
    properties_->SetLinearDamping(IsDynamic() ? linearDamping : 0.0f);
    properties_->SetAngularDamping(IsDynamic() ? angularDamping : 0.0f);
    properties_->SetMaxLinearVelocity(IsDynamic() ? maxLinearVelocity : kKeyframedMaxVelocity);
    properties_->SetMaxAngularVelocity(IsDynamic() ? maxAngularVelocity : kKeyframedMaxVelocity);
}

// Jolt's sleeping bodies must have none; Activate gives it to them.
void RigidBody::PushVelocity()
{
    if (!IsActive())
        return;
    jolt->SetLinearVelocityClamped(ToJolt(linearVelocity));
    jolt->SetAngularVelocityClamped(ToJolt(angularVelocity));
}

void RigidBody::PushShape()
{
    if (!jolt)
        return;
    if (MustWait())
    {
        if (!(m_pending & kPendingShape))
            world->Queue(this, [this] { PushShape(); });
        m_pending |= kPendingShape;
        return;
    }
    m_pending &= ~kPendingShape;
    Interface().SetShape(jolt->GetID(), PlacedShape(), false, JPH::EActivation::DontActivate);
    jolt->SetUseManifoldReduction(ReducesManifolds());
    jolt->SetEnhancedInternalEdgeRemoval(HasTriangles());
    world->BodyMoved(this);
}

void RigidBody::PushQuality()
{
    if (!jolt)
        return;
    // The ones that the original's table (0x82945750) never lets through what's fixed, however fast they are.
    const bool cast = collidable.quality == kQualityMoving || collidable.quality == kQualityCritical ||
                      collidable.quality == kQualityBullet || collidable.quality == kQualityCharacter;
    Interface().SetMotionQuality(jolt->GetID(), cast ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete);
    jolt->SetCollideKinematicVsNonDynamic(collidable.quality == kQualityReporting);
}
} // namespace physics

using physics::AsBody;
using physics::AsMotion;
using physics::AsWorldObject;

// 0x8296D258
void hkpRigidBodyCinfo_ctor(HavokRigidBodyCinfo* info)
{
    *info = HavokRigidBodyCinfo{};
    info->responseType[0] = kResponseSimple;
    info->contactCallbackDelay = kNoCallbacks;
    info->rotation = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    info->inertiaTensor[0].x = 1.0f;
    info->inertiaTensor[1].y = 1.0f;
    info->inertiaTensor[2].z = 1.0f;
    info->mass = 1.0f;
    info->materialAndLimits[0] = 0.0f;
    info->materialAndLimits[1] = 0.05f;
    info->materialAndLimits[2] = 0.5f;
    info->materialAndLimits[3] = 0.4f;
    info->materialAndLimits[4] = 200.0f;
    info->materialAndLimits[5] = 200.0f;
    info->materialAndLimits[6] = -1.0f;
    info->motionType = physics::kMotionDynamic;
    info->deactivationTypes[0] = 2;
    info->deactivationTypes[1] = 2;
}

// 0x8296A998
HavokReferencedObject* hkpRigidBody_ctorWithCinfo(void* body, const HavokRigidBodyCinfo* info)
{
    return new (body) physics::RigidBody(*info);
}

// 0x82967450
void hkpWorldObject_AddProperty(void* object, uint32_t key, uint64_t value)
{
    physics::WorldObject* const own = AsWorldObject(object);
    if (!own->FindProperty(key))
        own->properties.push_back(physics::Property{key, value});
}

// 0x82967598
void hkpWorldObject_EditProperty(void* object, uint32_t key, uint64_t value)
{
    for (physics::Property& property : AsWorldObject(object)->properties)
    {
        if (property.key == key)
        {
            property.value = value;
            return;
        }
    }
}

// 0x829674E0
void hkpWorldObject_RemoveProperty(uint64_t* out, void* object, uint32_t key)
{
    std::vector<physics::Property>& properties = AsWorldObject(object)->properties;
    const auto it =
        std::find_if(properties.begin(), properties.end(), [key](const physics::Property& p) { return p.key == key; });
    *out = 0;
    if (it == properties.end())
        return;
    *out = it->value;
    properties.erase(it);
}

void HavokEntity_ClearProperties(void* entity)
{
    AsWorldObject(entity)->properties.clear();
}

bool HavokEntity_HasProperty(void* entity, uint32_t key)
{
    return AsWorldObject(entity)->FindProperty(key) != nullptr;
}

void* HavokEntity_PropertyPointer(void* entity, uint32_t key)
{
    const physics::Property* const property = AsWorldObject(entity)->FindProperty(key);
    return property ? reinterpret_cast<void*>(static_cast<uintptr_t>(property->value)) : nullptr;
}

uint32_t HavokEntity_PropertyValue(void* entity, uint32_t key)
{
    const physics::Property* const property = AsWorldObject(entity)->FindProperty(key);
    return property ? static_cast<uint32_t>(property->value) : 0;
}

void* HavokEntity_UserData(void* entity)
{
    return AsWorldObject(entity)->userData;
}

void HavokEntity_SetUserData(void* entity, void* value)
{
    AsWorldObject(entity)->userData = value;
}

void HavokWorldObject_SetUserData(void* object, void* userData)
{
    AsWorldObject(object)->userData = userData;
}

const void* HavokEntity_Shape(void* entity)
{
    return AsWorldObject(entity)->collidable.shape;
}

const char* HavokEntity_Name(const void* entity)
{
    return static_cast<const physics::WorldObject*>(entity)->name;
}

void HavokEntity_SetName(void* entity, const char* name)
{
    AsWorldObject(entity)->name = name;
}

void* HavokEntity_World(void* entity)
{
    return AsWorldObject(entity)->world;
}

void* HavokEntity_Motion(void* entity)
{
    return &AsBody(entity)->motion;
}

uint8_t HavokEntity_MotionType(const void* entity)
{
    return AsBody(entity)->motion.type;
}

uint32_t HavokEntity_FilterInfo(const void* entity)
{
    return AsBody(entity)->collidable.filterInfo;
}

void HavokEntity_SetFilterInfo(void* entity, uint32_t info)
{
    AsBody(entity)->SetFilterInfo(info);
}

void HavokEntity_SetFilterInfoWord(void* entity, int32_t value)
{
    AsBody(entity)->SetFilterInfo(static_cast<uint32_t>(value));
}

uint16_t HavokEntity_Quality(const void* entity)
{
    return AsBody(entity)->collidable.quality;
}

void HavokEntity_SetQuality(void* entity, uint16_t value)
{
    AsBody(entity)->SetQuality(value);
}

float HavokEntity_Friction(const void* entity)
{
    return AsBody(entity)->friction;
}

float HavokEntity_Restitution(const void* entity)
{
    return AsBody(entity)->restitution;
}

void HavokEntity_SetFrictionAndRestitution(void* entity, float friction, float restitution)
{
    AsBody(entity)->friction = friction;
    AsBody(entity)->restitution = restitution;
}

void HavokEntity_SetContactCallbackDelay(void* entity, uint16_t value)
{
    AsBody(entity)->contactCallbackDelay = value;
}

HavokReferencedObject* HavokEntity_BreakOffListener(void* entity)
{
    return AsBody(entity)->breakOffListener;
}

void HavokEntity_SetBreakOffListener(void* entity, HavokReferencedObject* listener)
{
    AsBody(entity)->breakOffListener = listener;
}

HavokReferencedObject* HavokEntity_Clone(const void* entity)
{
    return AsBody(entity)->Clone();
}

// 0x8295DF88
void hkpEntity_AddCollisionListener(void* entity, void* listener)
{
    std::vector<HavokCollisionListener*>& listeners = AsBody(entity)->collisionListeners;
    const auto free = std::find(listeners.begin(), listeners.end(), nullptr);
    if (free != listeners.end())
        *free = static_cast<HavokCollisionListener*>(listener);
    else
        listeners.push_back(static_cast<HavokCollisionListener*>(listener));
}

// 0x8295DA48
void hkpEntity_RemoveCollisionListener(void* entity, void* listener)
{
    std::vector<HavokCollisionListener*>& listeners = AsBody(entity)->collisionListeners;
    std::replace(listeners.begin(), listeners.end(), static_cast<HavokCollisionListener*>(listener),
                 static_cast<HavokCollisionListener*>(nullptr));
}

void HavokEntity_CompactCollisionListeners(void* entity)
{
    std::erase(AsBody(entity)->collisionListeners, nullptr);
}

// 0x8295D880
bool hkpEntity_IsActive(void* entity)
{
    return AsBody(entity)->IsActive();
}

// 0x8295DAE0
void hkpEntity_Activate(void* entity)
{
    AsBody(entity)->Activate();
}

// 0x8295DC78
void hkpEntity_ActivateOrQueue(void* entity)
{
    physics::RigidBody* const body = AsBody(entity);
    if (body->world && body->world->IsLocked())
        body->world->Queue(body, [body] { body->Activate(); });
    else
        body->Activate();
}

// 0x8295DB70
void hkpEntity_Deactivate(void* entity)
{
    AsBody(entity)->Deactivate();
}

// 0x8296A518
void hkpRigidBody_SetDeactivatorType(void* entity, int32_t deactivatorType)
{
    constexpr int32_t kNever = 1;
    constexpr int32_t kNormal = 2;
    if (deactivatorType == kNever || deactivatorType == kNormal)
        AsBody(entity)->SetNeverSleeps(deactivatorType == kNever);
}

// 0x8296AC48. The game always asks for the filter's update.
void hkpRigidBody_SetMotionType(HavokRigidBody* body, int32_t motionType, int32_t activation, int32_t)
{
    physics::RigidBody* const own = AsBody(static_cast<void*>(body));
    const auto change = [own, motionType, activation] {
        own->SetMotionType(static_cast<physics::MotionType>(motionType));
        if (activation)
            own->Activate();
    };
    if (own->world && own->world->IsLocked())
        own->world->Queue(own, change);
    else
        change();
}

void HavokRigidBody_SetShape(void* body, HavokReferencedObject* shape)
{
    physics::RigidBody* const own = AsBody(body);
    const HavokShape* const next = physics::AsShape(shape);
    if (!own->world || !own->world->IsLocked())
    {
        own->ReplaceShape(next);
        return;
    }
    if (shape)
        hkReferencedObject_addReference(shape); // until then
    own->world->Queue(own, [own, next, shape] {
        own->ReplaceShape(next);
        if (shape)
            hkReferencedObject_removeReference(shape);
    });
}

// 0x82223CC0
void hkpRigidBody_setLinearVelocity(void* body, const Vec4* velocity)
{
    AsBody(body)->Activate();
    AsBody(body)->SetLinearVelocity(*velocity);
}

// 0x82223D78
void hkpRigidBody_setAngularVelocity(void* body, const Vec4* velocity)
{
    AsBody(body)->Activate();
    AsBody(body)->SetAngularVelocity(*velocity);
}

// 0x82339068
void hkpRigidBody_applyLinearImpulse(void* body, const Vec4* impulse)
{
    AsBody(body)->Activate();
    AsBody(body)->ApplyLinearImpulse(*impulse);
}

// 0x829670D0
float hkpRigidBody_getMass(void* motion)
{
    return AsMotion(motion)->Mass();
}

// 0x8296A5A8
void hkpRigidBody_setMass(void* body, float mass)
{
    AsBody(body)->SetMass(mass);
}

// 0x8296A5E8
void hkpRigidBody_setInertiaLocal(void* body, const Matrix44* inertia)
{
    AsBody(body)->SetInertia(*inertia);
}

// 0x8296A600
void hkpRigidBody_setInertiaInvLocal(void* body, const Matrix44* inverse)
{
    AsBody(body)->SetInverseInertia(*inverse);
}

// 0x8296AEA8
void hkpRigidBody_setCenterOfMassLocal(void* body, const Vec4* centre)
{
    AsBody(body)->SetCenterOfMass(*centre);
}

// 0x8296AEF8
void* hkpRigidBody_getStoredDynamicMotion(void* body)
{
    physics::RigidBody* const own = AsBody(body);
    return !own->IsDynamic() && own->hasSavedMotion ? &own->savedMotion : nullptr;
}

// 0x8296B078
void hkpRigidBody_setPosition(void* body, const Vec4* position)
{
    AsBody(body)->SetPose(position, nullptr);
}

// 0x8296B0C0
void hkpRigidBody_setRotation(void* body, const Vec4* rotation)
{
    AsBody(body)->SetPose(nullptr, rotation);
}

// 0x8296B108
void hkpRigidBody_setPositionAndRotation(void* body, const Vec4* position, const Vec4* rotation)
{
    AsBody(body)->SetPose(position, rotation);
}

// 0x8296B150
void hkpRigidBody_setTransform(void* body, const Matrix44* transform)
{
    Vec4 rotation;
    hkQuaternion_setFromRotation(&rotation, transform);
    AsBody(body)->SetPose(&transform->r[3], &rotation);
}

// 0x82967110
void hkpMotion_approxTransformAt(void* motion, float time, Matrix44* out)
{
    *out = AsMotion(motion)->body->TransformAt(time);
}

// 0x829DBDC0
void hkpKeyFrameUtility_applyHardKeyFrame(const Vec4* position, const Vec4* rotation, float inverseTime, void* body)
{
    physics::RigidBody* const own = AsBody(body);
    const JPH::Quat target = ToJoltQuat(*rotation);
    const JPH::Vec3 centre = ToJolt(*position) + target * ToJolt(own->centerOfMassLocal);
    const Vec4 linear = FromJolt((centre - ToJolt(own->centerOfMass1)) * inverseTime);
    hkpRigidBody_setLinearVelocity(body, &linear);

    Vec4 angular{};
    const JPH::Quat turn = (target * ToJoltQuat(own->rotation1).Conjugated()).Normalized();
    if (turn.GetXYZ().Length() > kLeastTurn)
    {
        JPH::Vec3 axis;
        float angle;
        turn.GetAxisAngle(axis, angle);
        angular = FromJolt(axis * (angle * inverseTime));
    }
    hkpRigidBody_setAngularVelocity(body, &angular);
}

void HavokEntity_ApplyPointImpulse(void* entity, const Vec4* impulse, const Vec4* point)
{
    AsBody(entity)->ApplyPointImpulse(*impulse, *point);
}

void HavokEntity_ApplyForceAt(void* entity, float time, const Vec4* force, const Vec4* point)
{
    HavokMotion_ApplyPointForce(HavokEntity_Motion(entity), time, force, point);
}

Vec4 HavokMotion_InverseInertiaAndMass(const void* motion)
{
    const auto* const own = static_cast<const physics::Motion*>(motion);
    return Placed(own->inverseInertia, own->inverseMass);
}

// Its inertia in its own space.
void HavokMotion_GetInertiaLocal(void* motion, Matrix44* out)
{
    *out = AsMotion(motion)->Inertia();
}

// And in the world.
void HavokMotion_GetInertiaWorld(void* motion, Matrix44* out)
{
    const physics::Motion* const own = AsMotion(motion);
    const Matrix44 inertia = own->Inertia();
    *out = FromJolt(InWorld(own->body->transform, JPH::Vec3(inertia.r[0].x, inertia.r[1].y, inertia.r[2].z)));
}

// Its inverse inertia in its own space.
void HavokMotion_GetInverseInertiaLocal(void* motion, Matrix44* out)
{
    const Vec4& inverse = AsMotion(motion)->inverseInertia;
    *out = Diagonal(inverse.x, inverse.y, inverse.z);
}

// And in the world.
void HavokMotion_GetInverseInertiaWorld(void* motion, Matrix44* out)
{
    const physics::Motion* const own = AsMotion(motion);
    *out = FromJolt(InWorld(own->body->transform, ToJolt(own->inverseInertia)));
}

void HavokMotion_SetLinearVelocity(void* motion, const Vec4* velocity)
{
    if (physics::RigidBody* const body = MovedBy(motion))
        body->SetLinearVelocity(*velocity);
}

void HavokMotion_SetAngularVelocity(void* motion, const Vec4* velocity)
{
    if (physics::RigidBody* const body = MovedBy(motion))
        body->SetAngularVelocity(*velocity);
}

void HavokMotion_ApplyPointImpulse(void* motion, const Vec4* impulse, const Vec4* point)
{
    if (physics::RigidBody* const body = MovedBy(motion))
        body->ApplyPointImpulse(*impulse, *point);
}

void HavokMotion_ApplyAngularImpulse(void* motion, const Vec4* impulse)
{
    if (physics::RigidBody* const body = MovedBy(motion))
        body->ApplyAngularImpulse(*impulse);
}

void HavokMotion_ApplyPointForce(void* motion, float deltaTime, const Vec4* force, const Vec4* point)
{
    const Vec4 impulse = FromJolt(ToJolt(*force) * deltaTime);
    HavokMotion_ApplyPointImpulse(motion, &impulse, point);
}

void HavokMotion_ApplyForce(void* motion, float deltaTime, const Vec4* v)
{
    if (physics::RigidBody* const body = MovedBy(motion))
        body->ApplyLinearImpulse(FromJolt(ToJolt(*v) * deltaTime));
}

void HavokMotion_ApplyTorque(void* motion, float deltaTime, const Vec4* v)
{
    if (physics::RigidBody* const body = MovedBy(motion))
        body->ApplyAngularImpulse(FromJolt(ToJolt(*v) * deltaTime));
}

Matrix44 HavokRigidBody_Transform(const void* body)
{
    return AsBody(body)->transform;
}

Vec4 HavokRigidBody_AxisY(const void* body)
{
    return AsBody(body)->transform.r[1];
}

Vec4 HavokRigidBody_AxisZ(const void* body)
{
    return AsBody(body)->transform.r[2];
}

Vec4 HavokEntity_Position(const void* entity)
{
    return AsBody(entity)->transform.r[3];
}

Vec4 HavokRigidBody_PreviousCenterOfMass(const void* body)
{
    return AsBody(body)->centerOfMass0;
}

Vec4 HavokRigidBody_CenterOfMass(const void* body)
{
    return AsBody(body)->centerOfMass1;
}

Vec4 HavokEntity_CenterOfMass(const void* entity)
{
    return AsBody(entity)->centerOfMass1;
}

Vec4 HavokRigidBody_Rotation(const void* body)
{
    return AsBody(body)->rotation1;
}

Vec4 HavokRigidBody_CenterOfMassLocal(const void* body)
{
    return AsBody(body)->centerOfMassLocal;
}

Vec4 HavokRigidBody_DeltaAngle(const void* body)
{
    return AsBody(body)->deltaAngle;
}

Vec4 HavokRigidBody_InverseInertiaAndMass(const void* body)
{
    return HavokMotion_InverseInertiaAndMass(&AsBody(body)->motion);
}

Vec4 HavokRigidBody_LinearVelocity(const void* body)
{
    return AsBody(body)->linearVelocity;
}

Vec4 HavokRigidBody_AngularVelocity(const void* body)
{
    return AsBody(body)->angularVelocity;
}

float HavokRigidBody_LinearDamping(const void* body)
{
    return AsBody(body)->linearDamping;
}

float HavokRigidBody_AngularDamping(const void* body)
{
    return AsBody(body)->angularDamping;
}

void HavokRigidBody_SetDamping(void* body, float a, float b)
{
    AsBody(body)->SetDamping(a, b);
}
