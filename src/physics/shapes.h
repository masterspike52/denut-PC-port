#pragma once

#include <set>
#include <vector>

#include "physics/jolt.h"
#include "physics/objects.h"

#include "libraries/havok.h"

// Every kind of shape but the list, which libraries/havok.h has as the game derives from it.
namespace physics
{
class SphereShape final : public HavokShape
{
public:
    explicit SphereShape(float radius_) : HavokShape(kShapeSphere, radius_) {}

protected:
    const JPH::Shape* Build(bool moving) const override;
};
static_assert(sizeof(SphereShape) <= sizeof(HavokSphereShape));

class CylinderShape final : public HavokShape
{
public:
    CylinderShape(const Vec4& a, const Vec4& b, float cylinderRadius_, float padding);
    Vec4 Centre() const override;

    Vec4 vertexA;
    Vec4 vertexB;
    float cylinderRadius; // without the padding, which is its radius

protected:
    const JPH::Shape* Build(bool moving) const override;
};

class TriangleShape final : public HavokShape
{
public:
    TriangleShape(const Vec4& a, const Vec4& b, const Vec4& c, float radius_);
    Vec4 Centre() const override;

    Vec4 vertices[3];

protected:
    const JPH::Shape* Build(bool moving) const override;
};

class BoxShape final : public HavokShape
{
public:
    BoxShape(const Vec4& halfExtents_, float radius_) : HavokShape(kShapeBox, radius_), halfExtents(halfExtents_) {}

    Vec4 halfExtents; // without the radius

protected:
    const JPH::Shape* Build(bool moving) const override;
};

class CapsuleShape final : public HavokShape
{
public:
    CapsuleShape(const Vec4& a, const Vec4& b, float radius_);
    Vec4 Centre() const override;

    Vec4 vertexA;
    Vec4 vertexB;

protected:
    const JPH::Shape* Build(bool moving) const override;
};

// hkpConvexVerticesShape, which only havok assets hold.
class ConvexVerticesShape final : public HavokShape
{
public:
    explicit ConvexVerticesShape(float radius_) : HavokShape(kShapeConvexVertices, radius_) {}
    Vec4 Centre() const override;

    std::vector<Vec4> vertices;
    std::vector<Vec4> planes; // outward normals, w the distance to add
    // Its hkpConvexVerticesConnectivity when it has one: the faces' vertices back to back and how many each has.
    bool hasConnectivity = false;
    std::vector<uint16_t> faceVertices;
    std::vector<uint8_t> faceVertexCounts;

protected:
    const JPH::Shape* Build(bool moving) const override;
};

class ConvexTranslateShape final : public HavokShape
{
public:
    ConvexTranslateShape(const HavokShape* child_, const Vec4& translation_); // takes a reference on the child
    ~ConvexTranslateShape() override;
    Vec4 Centre() const override;

    const HavokShape* child;
    Vec4 translation;

protected:
    const JPH::Shape* Build(bool moving) const override;
};

class ConvexTransformShape final : public HavokShape
{
public:
    ConvexTransformShape(const HavokShape* child_, const Matrix44& transform_); // takes a reference on the child
    ~ConvexTransformShape() override;
    Vec4 Centre() const override;

    const HavokShape* child;
    Matrix44 transform;

protected:
    const JPH::Shape* Build(bool moving) const override;
};

// hkpExtendedMeshShape: triangles in memory the game or an asset keeps, and shapes.
class ExtendedMeshShape final : public HavokShape
{
public:
    struct ShapesSubpart
    {
        HavokTrianglesSubpart materials{}; // only its first five fields, which every subpart starts with
        std::vector<const HavokShape*> shapes; // each with a reference
        bool hasTranslation = false;
        bool hasRotation = false;
        Vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f};
        Vec4 translation{};
    };

    // keyBits is how many of a key's bits, below the top one, tell the subpart.
    ExtendedMeshShape(float radius_, int32_t keyBits_);
    ~ExtendedMeshShape() override;

    void AddTriangles(const HavokTrianglesSubpart& part);
    const HavokMeshMaterial* MaterialOf(uint32_t key) const; // null for none
    uint32_t ShapesKey(int32_t subpart) const;

    bool IsContainer() const override { return true; }
    uint32_t FirstKey() const override;
    uint32_t NextKey(uint32_t key) const override;
    const HavokShape* ChildShape(uint32_t key, void* buffer) const override;
    uint32_t ChildFilterInfo(uint32_t key) const override;
    uint32_t KeyOf(const JPH::SubShapeID& id, bool moving, JPH::SubShapeID* rest) const override;
    bool MovingDiffers() const override { return !triangles.empty(); }

    int32_t keyBits;
    Vec4 scaling{1.0f, 1.0f, 1.0f, 0.0f};
    std::vector<HavokTrianglesSubpart> triangles;
    std::vector<ShapesSubpart> shapes;

protected:
    const JPH::Shape* Build(bool moving) const override;

private:
    void Vertices(const HavokTrianglesSubpart& part, int32_t index, JPH::Vec3* out) const;
    bool SkipsKey(uint32_t key) const; // a triangle without an area

    mutable uint32_t m_soleKey[2] = {kNoKey, kNoKey}; // the one part's when Jolt was given no other; a mesh's is none
};

// hkpMoppCode. Jolt builds its own trees, so there is nothing in it.
class MoppCode final : public HavokObject
{
public:
    static void* operator new(std::size_t size) { return Allocate(size); }
    static void* operator new(std::size_t, void* memory) { return memory; }
    static void operator delete(void* p) { Free(p); }
    static void operator delete(void*, void*) {}
};

// hkpMoppBvTreeShape: its collection, less the keys broken off it. Havok takes those out of its code.
class MoppTreeShape final : public HavokShape
{
public:
    explicit MoppTreeShape(const HavokShape* collection_); // takes a reference
    ~MoppTreeShape() override;

    bool IsContainer() const override { return true; }
    uint32_t FirstKey() const override { return collection->FirstKey(); }
    uint32_t NextKey(uint32_t key) const override { return collection->NextKey(key); }
    const HavokShape* ChildShape(uint32_t key, void* buffer) const override { return collection->ChildShape(key, buffer); }
    uint32_t ChildFilterInfo(uint32_t key) const override { return collection->ChildFilterInfo(key); }
    bool IsKeyEnabled(uint32_t key) const override;
    uint32_t KeyOf(const JPH::SubShapeID& id, bool moving, JPH::SubShapeID* rest) const override
    {
        return collection->KeyOf(id, moving, rest);
    }
    void DisableKeys(const uint32_t* keys, int32_t count) override;
    void RestoreKeys(const MoppTreeShape& source);
    uint32_t Revision() const override { return HavokShape::Revision() + collection->Revision(); }
    bool MovingDiffers() const override { return collection->MovingDiffers(); }

    const HavokShape* collection;

protected:
    const JPH::Shape* Build(bool moving) const override;

private:
    std::set<uint32_t> m_disabled;
};

inline const HavokShape* AsShape(const void* shape)
{
    return static_cast<const HavokShape*>(shape);
}

// The mesh a shape is or a tree holds, else null.
const ExtendedMeshShape* MeshOf(const HavokShape* shape);

// The shapes from a root down to what a hit on its Jolt shape is on, each with its key in the one before. A tree and
// its collection count as one, as they do in Havok's contacts.
struct ShapePath
{
    static constexpr int32_t kMaxLevels = 8;
    struct Level
    {
        const HavokShape* shape;
        uint32_t key;
    };

    ShapePath(const HavokShape* root, JPH::SubShapeID id, bool moving);
    ShapePath(const ShapePath&) = delete;
    ShapePath& operator=(const ShapePath&) = delete;
    uint32_t LeafKey() const { return levels[count - 1].key; } // kNoKey for a root that is no container
    bool IsEnabled() const;
    uint32_t FilterInfo(int32_t level) const { return levels[level - 1].shape->ChildFilterInfo(levels[level].key); }
    // Whether the other root's filter info collides with every child on the way, from the given level down.
    template <typename Filter>
    bool Collides(uint32_t otherInfo, const Filter& collide, int32_t from = 1) const
    {
        for (int32_t i = from; i < count; ++i)
        {
            if (!collide(otherInfo, FilterInfo(i)))
                return false;
        }
        return true;
    }

    int32_t count = 1;
    Level levels[kMaxLevels];

private:
    alignas(16) uint8_t m_buffer[kChildBufferSize]; // the last level's shape when it's a triangle
};

// Its box through the transform, {min, max}, without making a Jolt shape for a sphere or a triangle.
void ShapeBox(const HavokShape* shape, const Matrix44& transform, float tolerance, Vec4* aabb);
} // namespace physics
