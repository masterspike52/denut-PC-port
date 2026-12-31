#include "game/spring_actions.h"

#include <cmath>
#include <new>

#include "core/thread_context.h"
#include "game/actuator.h"
#include "game/avatars_showdown_town_util.h"
#include "game/world_query.h"

using namespace showdown_town;

namespace
{
constexpr int32_t kArrayMemoryClass = 23;
constexpr int32_t kActionMemoryClass = 41;
constexpr int32_t kPhantomMemoryClass = 49;
constexpr uint32_t kSpringFilterInfo = 21;
constexpr float kLeastLength = 0.001f;
constexpr float kCastTolerance = 1.1920929e-7f;

const HavokCdBody* Root(const HavokCdBody* body)
{
    while (const HavokCdBody* const parent = HavokCdBody_Parent(body))
        body = parent;
    return body;
}

// The key of the triangle or convex shape hit, or of the list or mesh child above it; -1 for other shapes.
uint32_t HitShapeKey(const HavokCdBody* body)
{
    const int32_t type = HavokShape_Type(HavokCdBody_Shape(body));
    const HavokCdBody* const parent = HavokCdBody_Parent(body);
    if (type == 4)
    {
        if (parent && HavokShape_Type(HavokCdBody_Shape(parent)) == 15)
        {
            const HavokCdBody* const grandparent = HavokCdBody_Parent(parent);
            if (grandparent && HavokShape_Type(HavokCdBody_Shape(grandparent)) == 10)
                return HavokCdBody_ShapeKey(parent);
        }
        return HavokCdBody_ShapeKey(body);
    }
    if ((type == 7 || type == 12 || type == 13) && parent)
    {
        const int32_t parentType = HavokShape_Type(HavokCdBody_Shape(parent));
        const bool above = parentType == 12 || parentType == 13 || parentType == 28;
        return HavokCdBody_ShapeKey(above ? parent : body);
    }
    return 0xFFFFFFFFu;
}

HavokAabbPhantom* NewPhantom(const Vec4* aabb)
{
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokAabbPhantom),
                                                      kPhantomMemoryClass);
    auto* const phantom = new (memory) HavokAabbPhantom(aabb, kSpringFilterInfo);
    phantom->memSizeAndFlags = sizeof(HavokAabbPhantom);
    return phantom;
}

// The box round the spring from point along direction, both in the body's space, grown by radius in x, y and z.
void SpringAabb(void* body, const Vec4& point, const Vec4& direction, float length, float radius, Vec4* aabb)
{
    if (!body)
    {
        aabb[0] = Vec4{-1.0f, -1.0f, -1.0f, -1.0f};
        aabb[1] = Vec4{1.0f, 1.0f, 1.0f, 1.0f};
        return;
    }
    const Matrix44 transform = HavokRigidBody_Transform(body);
    Vec4 from;
    Vec4 along;
    hkVector4_setTransformedPos(&from, &transform, &point);
    hkVector4_setRotatedDir(&along, &transform, &direction);
    const Vec4 to = Vec4_AddScaled(from, along, length);
    aabb[0] = Vec4{std::fmin(from.x, to.x) - radius, std::fmin(from.y, to.y) - radius,
                   std::fmin(from.z, to.z) - radius, std::fmin(from.w, to.w)};
    aabb[1] = Vec4{std::fmax(from.x, to.x) + radius, std::fmax(from.y, to.y) + radius,
                   std::fmax(from.z, to.z) + radius, std::fmax(from.w, to.w)};
}

// How fast the entity's own point there moves.
Vec4 PointVelocity(void* entity, const Vec4& point)
{
    const Vec4 arm = Vec4_Sub(point, HavokEntity_CenterOfMass(entity));
    return Vec4_Add(HavokRigidBody_LinearVelocity(entity), Vec3_Cross(HavokRigidBody_AngularVelocity(entity), arm));
}

void ApplyForceAt(void* motion, float deltaTime, const Vec4& force, const Vec4& point)
{
    HavokMotion_ApplyPointForce(motion, deltaTime, &force, &point);
}

Vec4 WithoutW(const Vec4& v)
{
    return Vec4{v.x, v.y, v.z, 0.0f};
}
} // namespace

// 0x82335E10
void SpringCastCollector::AddCdPoint(const HavokCdPoint* point)
{
    const HavokCdBody* const root = Root(point->hitBody);
    void* const entity = HavokCollidable_Entity(root);
    if (!entity || !HavokEntity_UserData(entity))
        return;
    hitKey = HitShapeKey(point->hitBody);
    if (entity == castingBody && HavokEntity_GetPartForShapeKey(entity, static_cast<int32_t>(hitKey)) == skippedShape)
    {
        hitKey = 0xFFFFFFFFu;
        return;
    }
    position = point->position;
    normal = point->normal;
    castRoot = Root(point->castBody);
    castShapeKey = HavokCdBody_ShapeKey(point->castBody);
    hitRoot = root;
    hitShapeKey = HavokCdBody_ShapeKey(point->hitBody);
    earlyOutDistance = point->normal.w;
}

// 0x82336090. The Xbox leaves skippedShape as it is.
HavokActionSpring::HavokActionSpring(float share, float radius) : HavokUnaryAction(nullptr, 0)
{
    this->radius = radius;
    hitForceScale = share;
    restLength = 1.0f;
    length = 0.0f;
    strength = 1000.0f;
    damping = 0.1f;
    pushesWhenShort = 1;
    pullsWhenLong = 1;
    isActive = 1;
    hitEntity = nullptr;
    hitShapeKey = 0xFFFFFFFFu;
    name = "Spring";
    hitPoint = Vec4{};
    hitDirection = Vec4{};
    closingVelocity = Vec4{};
    skippedShape = 0;
    Vec4 aabb[2];
    CalcPhantomAabb(aabb);
    phantom = NewPhantom(aabb);
}

// 0x823361C0
HavokActionSpring::~HavokActionSpring()
{
    if (phantom)
        hkReferencedObject_removeReference(phantom);
    phantom = nullptr;
}

// 0x82335DB0 frees the chunk by its memSizeAndFlags.
void HavokActionSpring::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

// 0x82336218
void HavokActionSpring::CalcPhantomAabb(Vec4* aabb)
{
    SpringAabb(entity, point, direction, restLength, radius, aabb);
}

// 0x823362E0. The Xbox wraps this in the Havok monitor's "TtSpring" timer.
void HavokActionSpring::ApplyAction(const HavokStepInfo* step)
{
    if (!isActive)
        return;
    Vec4 aabb[2];
    CalcPhantomAabb(aabb);
    hkpAabbPhantom_SetAabb(phantom, aabb);

    void* const body = this->entity;
    const Matrix44 transform = HavokRigidBody_Transform(body);
    Vec4 start;
    Vec4 along;
    hkVector4_setTransformedPos(&start, &transform, &point);
    hkVector4_setRotatedDir(&along, &transform, &this->direction);
    const Vec4 end = Vec4_AddScaled(start, along, restLength);

    HavokSphereShape sphere;
    hkpSphereShape_ctor(&sphere, radius);
    const Matrix44 from{
        {{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {start.x, start.y, start.z, start.w}}};
    HavokCollidable collidable;
    hkpCollidable_ctor(&collidable, &sphere, &from, 0);
    HavokCollidable_SetFilterInfo(&collidable, kSpringFilterInfo);
    HavokLinearCastInput input{};
    input.endPosition = end;
    input.maxExtraPenetration = kCastTolerance;
    input.startTolerance = kCastTolerance;
    SpringCastCollector collector;
    collector.castingBody = body;
    collector.skippedShape = skippedShape;
    hkpAabbPhantom__linearCast(phantom, &collidable, &input, &collector, &collector);
    if (!collector.castRoot)
    {
        this->length = restLength;
        return;
    }
    void* const entity = HavokCollidable_Entity(Root(collector.hitRoot));
    if (!entity)
        return;

    const float fraction = collector.normal.w;
    const float length = restLength * fraction;
    this->length = length;
    const Vec4 hit = Vec4_AddScaled(Vec4_Scaled(start, 1.0f - fraction), end, fraction);
    if (length < kLeastLength)
        return;
    const Vec4 direction = Vec4_Scaled(Vec4_Sub(hit, start), 1.0f / length);
    if (!((pushesWhenShort || length >= restLength) && (pullsWhenLong || length <= restLength)))
        return;

    hitEntity = entity;
    const Vec4 closing = Vec4_Sub(PointVelocity(entity, hit), PointVelocity(body, start));
    const float force = (length - restLength) * strength + damping * Vec4_Dot3(closing, direction);
    lastForce = Vec4_Scaled(direction, -(hitForceScale * force));
    hkpEntity_Activate(entity);
    ApplyForceAt(HavokEntity_Motion(entity), step->deltaTime, lastForce, hit);
    hkpEntity_Activate(body);
    ApplyForceAt(HavokEntity_Motion(body), step->deltaTime, Vec4_Scaled(direction, force), start);

    closingVelocity = WithoutW(closing);
    hitDirection = WithoutW(Vec4_Scaled(direction, -1.0f));
    hitPoint = WithoutW(Vec4_AddScaled(start, direction, this->length));
    hitShapeKey = collector.hitKey;
}

// 0x8233AAF0
void SpringRayCollector::AddRayHit(const HavokCdBody* body, const HavokRayHit* hit)
{
    HavokClosestRayHitCollector::AddRayHit(body, hit);
    if (HavokCollidable_Entity(Root(body)))
        hitKey = HitShapeKey(body);
    else
        rootCollidable = nullptr;
}

// 0x8233AC30. The Xbox leaves centreShare as it is.
HavokActionVehicleSpring::HavokActionVehicleSpring() : HavokUnaryAction(nullptr, 0)
{
    centreShare = 0.0f;
    pushesWhenShort = 1;
    pullsWhenLong = 1;
    isActive = 1;
    restLength = 1.0f;
    skipsCentreForce = 0;
    length = 0.0f;
    hitEntity = nullptr;
    strength = 1000.0f;
    hitShapeKey = 0xFFFFFFFFu;
    damping = 0.1f;
    carrierUserData = {nullptr, 0, kHavokArrayDontDeallocate};
    name = "Spring";
    hitPoint = Vec4{};
    hitDirection = Vec4{};
    closingVelocity = Vec4{};
    Vec4 aabb[2];
    CalcPhantomAabb(aabb);
    phantom = NewPhantom(aabb);
}

// 0x8233AD58
HavokActionVehicleSpring::~HavokActionVehicleSpring()
{
    if (phantom)
        hkReferencedObject_removeReference(phantom);
    phantom = nullptr;
    constexpr int32_t kItemSize = sizeof(void*);
    if (carrierUserData.capacityAndFlags >= 0)
        hkThreadMemory_deallocateChunk(t_havokThreadMemory, carrierUserData.data, kItemSize * carrierUserData.capacityAndFlags,
                                       kArrayMemoryClass);
}

// 0x8233AA90 frees the chunk by its memSizeAndFlags.
void HavokActionVehicleSpring::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

// 0x8233ADD8
void HavokActionVehicleSpring::CalcPhantomAabb(Vec4* aabb)
{
    SpringAabb(entity, point, direction, restLength, 0.0f, aabb);
}

// 0x8233AE70. The Xbox wraps this in the Havok monitor's "TtSpring" timer.
void HavokActionVehicleSpring::ApplyAction(const HavokStepInfo* step)
{
    if (!isActive)
        return;
    void* const body = this->entity;
    Vec4 aabb[2];
    CalcPhantomAabb(aabb);
    hkpAabbPhantom_SetAabb(phantom, aabb);

    const Matrix44 transform = HavokRigidBody_Transform(body);
    Vec4 start;
    Vec4 along;
    hkVector4_setTransformedPos(&start, &transform, &point);
    hkVector4_setRotatedDir(&along, &transform, &this->direction);
    HavokRayCastInput input{};
    input.from = start;
    input.to = Vec4_AddScaled(start, along, restLength);
    input.usesFilterInfo = false;
    input.filterInfo = kSpringFilterInfo;
    SpringRayCollector collector;
    collector.carrierUserData = &carrierUserData;
    hkpAabbPhantom_CastRayWithCollector(phantom, &input, &collector);
    if (!collector.rootCollidable)
    {
        this->length = restLength;
        return;
    }
    void* const entity = HavokCollidable_Entity(collector.rootCollidable);
    if (!entity)
        return;

    hkpEntity_Activate(entity);
    const float fraction = collector.fraction;
    const float length = restLength * fraction;
    this->length = length;
    const Vec4 hit = Vec4_AddScaled(Vec4_Scaled(input.from, 1.0f - fraction), input.to, fraction);
    if (length < kLeastLength)
        return;
    const Vec4 direction = Vec4_Scaled(Vec4_Sub(hit, start), 1.0f / length);
    if (!((pushesWhenShort || length >= restLength) && (pullsWhenLong || length <= restLength)))
        return;

    hitEntity = entity;
    const Vec4 closing = Vec4_Sub(PointVelocity(entity, hit), PointVelocity(body, start));
    const float force = (length - restLength) * strength + damping * Vec4_Dot3(closing, direction);
    lastForce = Vec4_Scaled(direction, -force);
    if (body != entity)
        ApplyForceAt(HavokEntity_Motion(entity), step->deltaTime, lastForce, hit);
    lastForce = Vec4_Scaled(direction, force);
    if (body != entity)
    {
        if (!skipsCentreForce)
        {
            const Vec4 centre = Vec4_Scaled(lastForce, centreShare);
            HavokRigidBody_ApplyForce(body, step->deltaTime, &centre);
        }
        const Vec4 rest = Vec4_Scaled(lastForce, 1.0f - centreShare);
        hkpEntity_Activate(body);
        ApplyForceAt(HavokEntity_Motion(body), step->deltaTime, rest, start);
    }

    closingVelocity = WithoutW(closing);
    hitDirection = WithoutW(Vec4_Scaled(direction, -1.0f));
    hitPoint = WithoutW(Vec4_AddScaled(start, direction, this->length));
    hitShapeKey = collector.hitKey;
}
