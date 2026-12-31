#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "game/asset_handlers.h"

// The objects under the Havok names libraries/havok.h declares, run on Jolt Physics. Nothing here needs Jolt's headers.

namespace JPH
{
class Shape;
class SubShapeID;
} // namespace JPH

struct HavokArray;
struct HavokStepInfo;
class HavokPhantomOverlapListener;

namespace physics
{
class World;
class WorldObject;
class RigidBody;
class ConstraintInstance;

constexpr uint32_t kNoKey = 0xFFFFFFFFu;
constexpr int32_t kChildBufferSize = 512; // what HavokShapeContainer_ChildShape's callers give

// Memory from the game's Havok allocator, in the low heap as asset data holds 32-bit addresses.
void* Allocate(std::size_t size);
void Free(void* block);
} // namespace physics

// hkReferencedObject's own vf1 to vf4, for objects that only count references.
class HavokObject : public HavokReferencedObject
{
public:
    void vf1() override {}
    void vf2() override {}
    void vf3() override {}
    void OnBeforeRelease() override {}
};

// hkpShape's type at +0x0C on the Xbox.
enum HavokShapeType : int32_t
{
    kShapeSphere = 2,
    kShapeCylinder = 3,
    kShapeTriangle = 4,
    kShapeBox = 5,
    kShapeCapsule = 6,
    kShapeConvexVertices = 7,
    kShapeList = 10,
    kShapeMoppTree = 11,
    kShapeConvexTranslate = 12,
    kShapeConvexTransform = 13,
    kShapeExtendedMesh = 15,
    kShapeTransform = 28,
};

// Every shape. A container's children go by shape keys, which stay Havok's as the game stores them.
class HavokShape : public HavokObject
{
public:
    explicit HavokShape(int32_t type_, float radius_ = 0.0f);
    ~HavokShape() override;
    HavokShape(const HavokShape&) = delete;
    HavokShape& operator=(const HavokShape&) = delete;
    static void* operator new(std::size_t size) { return physics::Allocate(size); }
    static void* operator new(std::size_t, void* memory) { return memory; }
    static void operator delete(void* p) { physics::Free(p); }
    static void operator delete(void*, void*) {}

    // The Jolt shape, made on first use and kept until Changed. Moving gives one that can touch a Jolt mesh, which
    // two meshes can't.
    const JPH::Shape* Jolt(bool moving = false) const;
    void Changed();                        // its geometry did
    void KeysChanged() { ++m_revision; }   // only which of its children are on, or what they're filtered by
    // Differs once either happened, for the bodies on it to follow.
    virtual uint32_t Revision() const { return m_revision; }

    virtual bool IsContainer() const { return false; }
    virtual uint32_t FirstKey() const { return physics::kNoKey; }
    virtual uint32_t NextKey(uint32_t) const { return physics::kNoKey; }
    // The child, built in the buffer when it's a triangle; null for a key it doesn't have.
    virtual const HavokShape* ChildShape(uint32_t, void*) const { return nullptr; }
    virtual uint32_t ChildFilterInfo(uint32_t) const { return 0; }
    virtual bool IsKeyEnabled(uint32_t) const { return true; }
    // The key of the child the id leads to in Jolt(moving), and what's left of the id in that child's.
    virtual uint32_t KeyOf(const JPH::SubShapeID&, bool, JPH::SubShapeID*) const { return physics::kNoKey; }
    virtual void DisableKeys(const uint32_t*, int32_t) {}
    virtual Vec4 Centre() const { return Vec4{}; } // a convex shape's
    // Whether Jolt gives another shape for a moving body.
    virtual bool MovingDiffers() const { return false; }

    int32_t type;
    float radius;
    void* userData = nullptr;

protected:
    // A new Jolt shape holding one reference for the caller.
    virtual const JPH::Shape* Build(bool moving) const = 0;

private:
    mutable std::atomic<const JPH::Shape*> m_jolt[2] = {};
    std::atomic<uint32_t> m_revision = 0;
};

// hkpCdBody: a shape placed in the world, or a shape's child under its parent.
struct HavokCdBody
{
    const HavokShape* shape;
    uint32_t key;
    const Matrix44* transform;
    const HavokCdBody* parent;
};

namespace physics
{
enum class OwnerType : uint8_t
{
    kNone = 0,
    kEntity = 1,
    kPhantom = 2,
};

// hkpCollidable: a root body with its owner.
struct Collidable : HavokCdBody
{
    WorldObject* owner;
    uint32_t filterInfo;
    uint16_t quality;
    OwnerType ownerType;
};

const Collidable* RootOf(const HavokCdBody* body);

struct Property
{
    uint32_t key;
    uint64_t value;
};

// hkpWorldObject: what a world holds that has a collidable.
class WorldObject : public HavokObject
{
public:
    WorldObject(const HavokShape* shape, OwnerType type, uint32_t filterInfo);
    ~WorldObject() override;
    WorldObject(const WorldObject&) = delete;
    WorldObject& operator=(const WorldObject&) = delete;
    static void* operator new(std::size_t size) { return Allocate(size); }
    static void* operator new(std::size_t, void* memory) { return memory; }
    static void operator delete(void* p) { Free(p); }
    static void operator delete(void*, void*) {}

    void SetShape(const HavokShape* shape); // takes a reference and drops the old one's
    const Property* FindProperty(uint32_t key) const;

    World* world = nullptr;
    void* userData = nullptr;
    Collidable collidable;
    const char* name = nullptr;
    std::vector<Property> properties;
};

// hkpPhantom. Its type is hkpPhantom's vf5: 0 for a box, 1 or 2 for a shape.
class Phantom : public WorldObject
{
public:
    Phantom(const HavokShape* shape, uint32_t filterInfo) : WorldObject(shape, OwnerType::kPhantom, filterInfo) {}

    virtual uint32_t PhantomType() const = 0;
    virtual HavokReferencedObject* ClonePhantom() const = 0;
    virtual void WorldBox(Vec4* aabb) const = 0;
    // Hears of a collidable whose box started or stopped touching this one's.
    virtual void OverlapAdded(const HavokCdBody* other);
    virtual void OverlapRemoved(const HavokCdBody* other);

    std::vector<const HavokCdBody*> overlaps;           // less those a listener rejected
    std::vector<HavokPhantomOverlapListener*> listeners; // null once removed
    std::vector<const HavokCdBody*> touching;           // all it was told of, for its world
};
} // namespace physics

// hkpAction, the base both of the game's kinds of action share.
class HavokAction : public HavokObject
{
public:
    explicit HavokAction(uint32_t userData) : userData(userData) { referenceCount = 1; }

    virtual void ApplyAction(const HavokStepInfo* step) = 0;
    virtual HavokReferencedObject* Clone(const HavokArray* entities, const HavokArray* phantoms);
    virtual int32_t EntityCount() const = 0;
    virtual void* EntityAt(int32_t index) const = 0;
    virtual void EntityGone(void* entity) = 0; // it's leaving the world

    physics::World* world = nullptr; // 0x08, its world
    uint32_t userData;               // 0x10, its user data
    const char* name = nullptr;      // 0x14, its name
};
