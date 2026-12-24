#include "physics/shapes.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

#pragma warning(push, 0)
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/EmptyShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/TriangleShape.h>
#pragma warning(pop)

using physics::kNoKey;

namespace
{
constexpr uint32_t kShapesKeyBit = 0x80000000u;
constexpr float kLeastSize = 1e-3f; // Jolt takes no shape without a size
constexpr float kDegenerateArea = 1e-7f; // flt_82D77574

using ShapeRef = JPH::RefConst<JPH::Shape>;

struct Part
{
    ShapeRef shape;
    uint32_t key;
    JPH::Vec3 position = JPH::Vec3::sZero();
    JPH::Quat rotation = JPH::Quat::sIdentity();
};

void AddReference(const HavokShape* shape)
{
    if (shape)
        hkReferencedObject_addReference(const_cast<HavokShape*>(shape));
}

void RemoveReference(const HavokShape* shape)
{
    if (shape)
        HavokReferencedObject_RemoveReference(const_cast<HavokShape*>(shape));
}

// What Build gives: the shape with one reference for its caller.
const JPH::Shape* Give(const ShapeRef& shape)
{
    shape->AddRef();
    return shape.GetPtr();
}

ShapeRef Empty()
{
    return new JPH::EmptyShape;
}

// A shape along Jolt's y axis stood between two points.
ShapeRef Between(const JPH::Shape* shape, JPH::Vec3Arg a, JPH::Vec3Arg b)
{
    const JPH::Quat rotation = JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), (b - a).NormalizedOr(JPH::Vec3::sAxisY()));
    return new JPH::RotatedTranslatedShape((a + b) * 0.5f, rotation, shape);
}

ShapeRef BoxOf(JPH::Vec3Arg halfExtents, float radius)
{
    const JPH::Vec3 whole = JPH::Vec3::sMax(halfExtents + JPH::Vec3::sReplicate(radius), JPH::Vec3::sReplicate(kLeastSize));
    return new JPH::BoxShape(whole, std::max(radius, 0.0f));
}

// The parts as one shape. Jolt makes no compound of a single one, so that one's key is handed back instead.
const JPH::Shape* Combine(const std::vector<Part>& parts, uint32_t* soleKey)
{
    *soleKey = kNoKey;
    if (parts.empty())
        return Give(Empty());
    if (parts.size() == 1)
    {
        const Part& part = parts[0];
        *soleKey = part.key;
        if (part.position.IsNearZero() && part.rotation.IsClose(JPH::Quat::sIdentity()))
            return Give(part.shape);
        return Give(new JPH::RotatedTranslatedShape(part.position, part.rotation, part.shape));
    }
    JPH::StaticCompoundShapeSettings settings;
    settings.mSubShapes.reserve(parts.size());
    for (const Part& part : parts)
        settings.AddShape(part.position, part.rotation, part.shape, part.key);
    const JPH::ShapeSettings::ShapeResult result = settings.Create();
    return Give(result.IsValid() ? ShapeRef(result.Get()) : Empty());
}

// The key Combine gave the part the id leads to. sub gets that part's own shape.
uint32_t PartKey(const JPH::Shape* shape, uint32_t soleKey, const JPH::SubShapeID& id, JPH::SubShapeID* rest,
                 const JPH::Shape** sub)
{
    if (soleKey != kNoKey || shape->GetSubType() != JPH::EShapeSubType::StaticCompound)
    {
        *rest = id;
        *sub = shape;
        return soleKey;
    }
    const auto* const compound = static_cast<const JPH::StaticCompoundShape*>(shape);
    const JPH::uint32 index = compound->GetSubShapeIndexFromID(id, *rest);
    if (index >= compound->GetNumSubShapes())
        return kNoKey;
    *sub = compound->GetSubShape(index).mShape;
    return compound->GetCompoundUserData(index);
}

// A hull's vertex moved out so that every face it's on is the radius further away.
// A plane's own distance may already have the radius in it, so supports has how far the vertices reach along each.
JPH::Vec3 Grown(JPH::Vec3Arg vertex, const std::vector<Vec4>& planes, const std::vector<float>& supports, float radius)
{
    constexpr float kOnFace = 0.01f;
    constexpr float kSoftness = 1e-3f; // keeps faces that are nearly one plane from asking for a far point
    constexpr float kFurthest = 4.0f;
    JPH::Mat44 sum = JPH::Mat44::sScale(kSoftness);
    JPH::Vec3 normals = JPH::Vec3::sZero();
    for (std::size_t i = 0; i < planes.size(); ++i)
    {
        const JPH::Vec3 normal = physics::ToJolt(planes[i]);
        if (normal.Dot(vertex) < supports[i] - kOnFace)
            continue;
        const JPH::Mat44 outer = JPH::Mat44::sOuterProduct(normal, normal);
        for (JPH::uint column = 0; column < 3; ++column)
            sum.SetColumn3(column, sum.GetColumn3(column) + outer.GetColumn3(column));
        normals += normal;
    }
    JPH::Vec3 move = sum.Inversed3x3().Multiply3x3(normals * radius);
    const float length = move.Length();
    if (length > radius * kFurthest)
        move *= radius * kFurthest / length;
    return vertex + move;
}

Vec4 Middle(const Vec4& a, const Vec4& b)
{
    return Vec4{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f, 0.0f};
}

Vec4 Transformed(const Matrix44& transform, const Vec4& point)
{
    Vec4 out;
    hkVector4_setTransformedPos(&out, &transform, &point);
    return out;
}

// hkpTriangleUtil::isDegenerate, 0x82937FE8, less its test of the edges' products.
bool IsDegenerate(const JPH::Vec3* v)
{
    return (v[0] - v[1]).Cross(v[0] - v[2]).LengthSq() < kDegenerateArea;
}

const physics::MoppTreeShape* AsTree(const HavokShape* shape)
{
    return shape && shape->type == kShapeMoppTree ? static_cast<const physics::MoppTreeShape*>(shape) : nullptr;
}
} // namespace

HavokShape::HavokShape(int32_t type_, float radius_) : type(type_), radius(radius_)
{
    referenceCount = 1;
}

HavokShape::~HavokShape()
{
    Changed();
}

const JPH::Shape* HavokShape::Jolt(bool moving) const
{
    std::atomic<const JPH::Shape*>& slot = m_jolt[moving && MovingDiffers() ? 1 : 0];
    if (const JPH::Shape* const shape = slot.load(std::memory_order_acquire))
        return shape;
    const JPH::Shape* const made = Build(moving);
    const JPH::Shape* expected = nullptr;
    if (slot.compare_exchange_strong(expected, made, std::memory_order_acq_rel))
        return made;
    made->Release();
    return expected;
}

void HavokShape::Changed()
{
    for (std::atomic<const JPH::Shape*>& slot : m_jolt)
    {
        if (const JPH::Shape* const shape = slot.exchange(nullptr))
            shape->Release();
    }
    KeysChanged();
}

// 0x8292AA18
HavokListShape::HavokListShape(HavokReferencedObject* const* shapes, int32_t count) : HavokShape(kShapeList)
{
    children.reserve(static_cast<std::size_t>(std::max(count, 0)));
    for (int32_t i = 0; i < count; ++i)
    {
        const auto* const shape = static_cast<const HavokShape*>(shapes[i]);
        AddReference(shape);
        children.push_back(Child{shape, 0, true});
    }
}

// 0x829298B8
HavokListShape::~HavokListShape()
{
    for (const Child& child : children)
        RemoveReference(child.shape);
}

uint32_t HavokListShape::FirstKey() const
{
    return NextKey(kNoKey);
}

uint32_t HavokListShape::NextKey(uint32_t key) const
{
    for (++key; key < children.size(); ++key)
    {
        if (children[key].enabled)
            return key;
    }
    return kNoKey;
}

const HavokShape* HavokListShape::ChildShape(uint32_t key, void*) const
{
    return key < children.size() ? children[key].shape : nullptr;
}

uint32_t HavokListShape::ChildFilterInfo(uint32_t key) const
{
    return key < children.size() ? children[key].filterInfo : 0;
}

bool HavokListShape::IsKeyEnabled(uint32_t key) const
{
    return key >= children.size() || children[key].enabled;
}

uint32_t HavokListShape::KeyOf(const JPH::SubShapeID& id, bool moving, JPH::SubShapeID* rest) const
{
    const JPH::Shape* const shape = Jolt(moving);
    const JPH::Shape* sub;
    return PartKey(shape, m_soleKey[moving && MovingDiffers() ? 1 : 0], id, rest, &sub);
}

void HavokListShape::DisableKeys(const uint32_t* keys, int32_t count)
{
    for (int32_t i = 0; i < count; ++i)
    {
        if (keys[i] < children.size())
            children[keys[i]].enabled = false;
    }
    KeysChanged();
}

bool HavokListShape::MovingDiffers() const
{
    return std::any_of(children.begin(), children.end(),
                       [](const Child& child) { return child.shape && child.shape->MovingDiffers(); });
}

const JPH::Shape* HavokListShape::Build(bool moving) const
{
    std::vector<Part> parts;
    parts.reserve(children.size());
    for (uint32_t i = 0; i < children.size(); ++i)
    {
        if (children[i].shape)
            parts.push_back(Part{children[i].shape->Jolt(moving), i});
    }
    return Combine(parts, &m_soleKey[moving && MovingDiffers() ? 1 : 0]);
}

HavokReferencedObject* hkpListShape_ctor_8292AA18(void* shape, HavokReferencedObject* const* shapes, int32_t count)
{
    return new (shape) HavokListShape(shapes, count);
}

// 0x829297A8
void hkpListShape_setCollisionFilterInfo(HavokListShape* shape, int32_t index, uint32_t filterInfo)
{
    shape->children[static_cast<std::size_t>(index)].filterInfo = filterInfo;
    shape->KeysChanged();
}

// 0x82929638. Jolt keeps its shape's own box.
void hkpListShape_recalcAabbExtents(HavokListShape*) {}

HavokReferencedObject* HavokListShape_ChildShape(HavokListShape* shape, int32_t index)
{
    return const_cast<HavokShape*>(shape->children[static_cast<std::size_t>(index)].shape);
}

void* HavokListShape_Container(HavokListShape* shape)
{
    return shape;
}

int32_t HavokListShape_ChildCount(HavokListShape* shape)
{
    return static_cast<int32_t>(shape->children.size());
}

void HavokListShape_EnableChild(HavokListShape* shape, int32_t index, bool enable)
{
    bool& enabled = shape->children[static_cast<std::size_t>(index)].enabled;
    if (enabled == enable)
        return;
    enabled = enable;
    shape->KeysChanged();
}

namespace physics
{
const JPH::Shape* SphereShape::Build(bool) const
{
    return Give(new JPH::SphereShape(std::max(radius, kLeastSize)));
}

CylinderShape::CylinderShape(const Vec4& a, const Vec4& b, float cylinderRadius_, float padding)
    : HavokShape(kShapeCylinder, padding), vertexA(a), vertexB(b), cylinderRadius(cylinderRadius_)
{
}

Vec4 CylinderShape::Centre() const
{
    return Middle(vertexA, vertexB);
}

const JPH::Shape* CylinderShape::Build(bool) const
{
    const JPH::Vec3 a = ToJolt(vertexA);
    const JPH::Vec3 b = ToJolt(vertexB);
    const float halfHeight = std::max((b - a).Length() * 0.5f + radius, kLeastSize);
    const float whole = std::max(cylinderRadius + radius, kLeastSize);
    const float rounding = std::clamp(radius, 0.0f, std::min(halfHeight, whole));
    return Give(Between(new JPH::CylinderShape(halfHeight, whole, rounding), a, b));
}

TriangleShape::TriangleShape(const Vec4& a, const Vec4& b, const Vec4& c, float radius_)
    : HavokShape(kShapeTriangle, radius_), vertices{a, b, c}
{
}

Vec4 TriangleShape::Centre() const
{
    constexpr float kThird = 1.0f / 3.0f;
    return Vec4{(vertices[0].x + vertices[1].x + vertices[2].x) * kThird,
                (vertices[0].y + vertices[1].y + vertices[2].y) * kThird,
                (vertices[0].z + vertices[1].z + vertices[2].z) * kThird, 0.0f};
}

const JPH::Shape* TriangleShape::Build(bool) const
{
    return Give(new JPH::TriangleShape(ToJolt(vertices[0]), ToJolt(vertices[1]), ToJolt(vertices[2]), radius));
}

const JPH::Shape* BoxShape::Build(bool) const
{
    return Give(BoxOf(ToJolt(halfExtents), radius));
}

CapsuleShape::CapsuleShape(const Vec4& a, const Vec4& b, float radius_)
    : HavokShape(kShapeCapsule, radius_), vertexA(a), vertexB(b)
{
}

Vec4 CapsuleShape::Centre() const
{
    return Middle(vertexA, vertexB);
}

const JPH::Shape* CapsuleShape::Build(bool) const
{
    const JPH::Vec3 a = ToJolt(vertexA);
    const JPH::Vec3 b = ToJolt(vertexB);
    const float halfHeight = (b - a).Length() * 0.5f;
    const float whole = std::max(radius, kLeastSize);
    if (halfHeight < kLeastSize)
        return Give(Between(new JPH::SphereShape(whole), a, b));
    return Give(Between(new JPH::CapsuleShape(halfHeight, whole), a, b));
}

Vec4 ConvexVerticesShape::Centre() const
{
    Vec4 box[2];
    ShapeBox(this, *Matrix4_GetIdentity(), 0.0f, box);
    return Middle(box[0], box[1]);
}

const JPH::Shape* ConvexVerticesShape::Build(bool) const
{
    if (vertices.empty())
        return Give(Empty());
    std::vector<float> supports;
    supports.reserve(planes.size());
    for (const Vec4& plane : planes)
    {
        float furthest = -FLT_MAX;
        for (const Vec4& vertex : vertices)
            furthest = std::max(furthest, ToJolt(plane).Dot(ToJolt(vertex)));
        supports.push_back(furthest);
    }
    JPH::Array<JPH::Vec3> points;
    points.reserve(vertices.size());
    JPH::AABox box;
    for (const Vec4& vertex : vertices)
    {
        const JPH::Vec3 point = ToJolt(vertex);
        points.push_back(Grown(point, planes, supports, radius));
        box.Encapsulate(point);
    }
    const JPH::ShapeSettings::ShapeResult hull = JPH::ConvexHullShapeSettings(points, radius).Create();
    if (hull.IsValid())
        return Give(hull.Get());
    // One too flat or too small for a hull is stood for by its box.
    return Give(new JPH::RotatedTranslatedShape(box.GetCenter(), JPH::Quat::sIdentity(), BoxOf(box.GetExtent(), radius)));
}

// 0x8292B3A0
ConvexTranslateShape::ConvexTranslateShape(const HavokShape* child_, const Vec4& translation_)
    : HavokShape(kShapeConvexTranslate, child_->radius), child(child_),
      translation{translation_.x, translation_.y, translation_.z, 0.0f}
{
    AddReference(child);
}

ConvexTranslateShape::~ConvexTranslateShape()
{
    RemoveReference(child);
}

Vec4 ConvexTranslateShape::Centre() const
{
    const Vec4 centre = child->Centre();
    return Vec4{centre.x + translation.x, centre.y + translation.y, centre.z + translation.z, 0.0f};
}

const JPH::Shape* ConvexTranslateShape::Build(bool moving) const
{
    return Give(new JPH::RotatedTranslatedShape(ToJolt(translation), JPH::Quat::sIdentity(), child->Jolt(moving)));
}

// 0x829361E8
ConvexTransformShape::ConvexTransformShape(const HavokShape* child_, const Matrix44& transform_)
    : HavokShape(kShapeConvexTransform, child_->radius), child(child_), transform(transform_)
{
    AddReference(child);
}

ConvexTransformShape::~ConvexTransformShape()
{
    RemoveReference(child);
}

Vec4 ConvexTransformShape::Centre() const
{
    const Vec4 centre = child->Centre();
    return Transformed(transform, centre);
}

const JPH::Shape* ConvexTransformShape::Build(bool moving) const
{
    constexpr float kScaleTolerance = 1e-4f;
    JPH::Vec3 scale;
    const JPH::Mat44 placed = ToJolt(transform).Decompose(scale);
    ShapeRef shape = child->Jolt(moving);
    if (!scale.IsClose(JPH::Vec3::sOne(), kScaleTolerance))
        shape = new JPH::ScaledShape(shape, shape->MakeScaleValid(scale));
    return Give(new JPH::RotatedTranslatedShape(placed.GetTranslation(), placed.GetQuaternion().Normalized(), shape));
}

// 0x8292CC40
ExtendedMeshShape::ExtendedMeshShape(float radius_, int32_t keyBits_)
    : HavokShape(kShapeExtendedMesh, radius_), keyBits(keyBits_)
{
}

ExtendedMeshShape::~ExtendedMeshShape()
{
    for (const ShapesSubpart& part : shapes)
    {
        for (const HavokShape* const shape : part.shapes)
            RemoveReference(shape);
    }
}

void ExtendedMeshShape::AddTriangles(const HavokTrianglesSubpart& part)
{
    triangles.push_back(part);
    Changed();
}

// 0x8292C2D8
const HavokMeshMaterial* ExtendedMeshShape::MaterialOf(uint32_t key) const
{
    const std::size_t part = (key & ~kShapesKeyBit) >> (32 - keyBits);
    const uint32_t index = key & (0xFFFFFFFFu >> keyBits);
    const HavokTrianglesSubpart* subpart = nullptr;
    if (key & kShapesKeyBit)
        subpart = part < shapes.size() ? &shapes[part].materials : nullptr;
    else
        subpart = part < triangles.size() ? &triangles[part] : nullptr;
    if (!subpart || !subpart->materialIndices)
        return nullptr;
    const uint8_t* const at = subpart->materialIndices + static_cast<std::size_t>(subpart->materialIndexStride) * index;
    const int32_t material = subpart->materialIndexKind == 1 ? *at : *reinterpret_cast<const uint16_t*>(at);
    return reinterpret_cast<const HavokMeshMaterial*>(reinterpret_cast<const uint8_t*>(subpart->materials) +
                                                      material * subpart->materialStride);
}

uint32_t ExtendedMeshShape::ShapesKey(int32_t subpart) const
{
    return kShapesKeyBit | static_cast<uint32_t>(subpart) << (32 - keyBits);
}

// 0x8292D548
uint32_t ExtendedMeshShape::FirstKey() const
{
    if (triangles.empty() && shapes.empty())
        return kNoKey;
    const uint32_t first = triangles.empty() ? kShapesKeyBit : 0;
    const bool there = triangles.empty() ? !shapes[0].shapes.empty() : triangles[0].triangleCount > 0;
    return there && !SkipsKey(first) ? first : NextKey(first);
}

// 0x8292D610
uint32_t ExtendedMeshShape::NextKey(uint32_t key) const
{
    bool inShapes = (key & kShapesKeyBit) != 0;
    std::size_t part = (key & ~kShapesKeyBit) >> (32 - keyBits);
    uint32_t index = (key & (0xFFFFFFFFu >> keyBits)) + 1;
    for (;;)
    {
        const std::size_t parts = inShapes ? shapes.size() : triangles.size();
        if (part >= parts)
        {
            if (inShapes || shapes.empty())
                return kNoKey;
            inShapes = true;
            part = 0;
            index = 0;
            continue;
        }
        const auto count = inShapes ? static_cast<uint32_t>(shapes[part].shapes.size())
                                    : static_cast<uint32_t>(std::max(triangles[part].triangleCount, 0));
        if (index >= count)
        {
            ++part;
            index = 0;
            continue;
        }
        const uint32_t next =
            static_cast<uint32_t>(part) << (32 - keyBits) | index | (inShapes ? kShapesKeyBit : 0u);
        if (!SkipsKey(next))
            return next;
        ++index;
    }
}

bool ExtendedMeshShape::SkipsKey(uint32_t key) const
{
    if (key & kShapesKeyBit)
        return false;
    JPH::Vec3 corners[3];
    Vertices(triangles[key >> (32 - keyBits)], static_cast<int32_t>(key & (0xFFFFFFFFu >> keyBits)), corners);
    return IsDegenerate(corners);
}

void ExtendedMeshShape::Vertices(const HavokTrianglesSubpart& part, int32_t index, JPH::Vec3* out) const
{
    const uint8_t* const row = reinterpret_cast<const uint8_t*>(part.indices) + static_cast<std::ptrdiff_t>(index) * part.indexStride;
    // A strip turns every other triangle round.
    const int32_t turned = static_cast<int8_t>(part.flipsOddTriangles) & index;
    const int32_t order[3] = {0, turned + 1, (turned ^ 1) + 1};
    for (int32_t i = 0; i < 3; ++i)
    {
        const uint32_t vertex = part.indexKind == 1 ? reinterpret_cast<const uint16_t*>(row)[order[i]]
                                                : reinterpret_cast<const uint32_t*>(row)[order[i]];
        const auto* const at = reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(part.vertices) +
                                                              static_cast<std::size_t>(vertex) *
                                                                  static_cast<std::size_t>(part.vertexStride));
        out[i] = JPH::Vec3(at[0], at[1], at[2]) * ToJolt(scaling);
    }
}

// 0x8292D740
const HavokShape* ExtendedMeshShape::ChildShape(uint32_t key, void* buffer) const
{
    const std::size_t part = (key & ~kShapesKeyBit) >> (32 - keyBits);
    const uint32_t index = key & (0xFFFFFFFFu >> keyBits);
    HavokShape* made;
    if (key & kShapesKeyBit)
    {
        if (part >= shapes.size() || index >= shapes[part].shapes.size())
            return nullptr;
        const ShapesSubpart& subpart = shapes[part];
        const HavokShape* const shape = subpart.shapes[index];
        if (!subpart.hasTranslation && !subpart.hasRotation)
            return shape;
        if (subpart.hasRotation)
        {
            Matrix44 transform;
            hkRotation_setFromQuaternion(&transform, &subpart.rotation);
            transform.r[3] = subpart.translation;
            made = new (buffer) ConvexTransformShape(shape, transform);
        }
        else
        {
            made = new (buffer) ConvexTranslateShape(shape, subpart.translation);
        }
        RemoveReference(shape); // nothing destroys what's in the buffer
    }
    else
    {
        if (part >= triangles.size() || index >= static_cast<uint32_t>(triangles[part].triangleCount))
            return nullptr;
        JPH::Vec3 corners[3];
        Vertices(triangles[part], static_cast<int32_t>(index), corners);
        made = new (buffer) TriangleShape(FromJolt(corners[0]), FromJolt(corners[1]), FromJolt(corners[2]), radius);
    }
    made->memSizeAndFlags = 0;
    return made;
}

// 0x8292C380
uint32_t ExtendedMeshShape::ChildFilterInfo(uint32_t key) const
{
    const HavokMeshMaterial* const material = MaterialOf(key);
    return material ? material->filterInfo : 0;
}

uint32_t ExtendedMeshShape::KeyOf(const JPH::SubShapeID& id, bool moving, JPH::SubShapeID* rest) const
{
    const JPH::Shape* sub = nullptr;
    const uint32_t key = PartKey(Jolt(moving), m_soleKey[moving && MovingDiffers() ? 1 : 0], id, rest, &sub);
    if (key != kNoKey || !sub || sub->GetSubType() != JPH::EShapeSubType::Mesh)
        return key;
    const uint32_t triangle = static_cast<const JPH::MeshShape*>(sub)->GetTriangleUserData(*rest);
    *rest = JPH::SubShapeID();
    return triangle;
}

const JPH::Shape* ExtendedMeshShape::Build(bool moving) const
{
    std::vector<Part> parts;
    JPH::TriangleList faces;
    for (std::size_t part = 0; part < triangles.size(); ++part)
    {
        const HavokTrianglesSubpart& subpart = triangles[part];
        for (int32_t i = 0; i < subpart.triangleCount; ++i)
        {
            JPH::Vec3 corners[3];
            Vertices(subpart, i, corners);
            if (IsDegenerate(corners))
                continue;
            const uint32_t key = static_cast<uint32_t>(part) << (32 - keyBits) | static_cast<uint32_t>(i);
            if (moving)
                parts.push_back(Part{new JPH::TriangleShape(corners[0], corners[1], corners[2], radius), key});
            else
                faces.push_back(JPH::Triangle(corners[0], corners[1], corners[2], 0, key));
        }
    }
    if (!faces.empty())
    {
        JPH::MeshShapeSettings settings(faces);
        settings.mPerTriangleUserData = true;
        const JPH::ShapeSettings::ShapeResult mesh = settings.Create();
        if (mesh.IsValid())
            parts.push_back(Part{mesh.Get(), kNoKey});
    }
    for (std::size_t part = 0; part < shapes.size(); ++part)
    {
        const ShapesSubpart& subpart = shapes[part];
        for (std::size_t i = 0; i < subpart.shapes.size(); ++i)
        {
            Part made{subpart.shapes[i]->Jolt(moving),
                      ShapesKey(static_cast<int32_t>(part)) | static_cast<uint32_t>(i)};
            if (subpart.hasTranslation || subpart.hasRotation)
                made.position = ToJolt(subpart.translation);
            if (subpart.hasRotation)
                made.rotation = ToJoltQuat(subpart.rotation);
            parts.push_back(made);
        }
    }
    return Combine(parts, &m_soleKey[moving && MovingDiffers() ? 1 : 0]);
}

// 0x82934250
MoppTreeShape::MoppTreeShape(const HavokShape* collection_) : HavokShape(kShapeMoppTree), collection(collection_)
{
    AddReference(collection);
}

MoppTreeShape::~MoppTreeShape()
{
    RemoveReference(collection);
}

bool MoppTreeShape::IsKeyEnabled(uint32_t key) const
{
    return !m_disabled.contains(key) && collection->IsKeyEnabled(key);
}

void MoppTreeShape::DisableKeys(const uint32_t* keys, int32_t count)
{
    m_disabled.insert(keys, keys + count);
    if (collection->type == kShapeList)
        const_cast<HavokShape*>(collection)->DisableKeys(keys, count);
    KeysChanged();
}

void MoppTreeShape::RestoreKeys(const MoppTreeShape& source)
{
    if (m_disabled == source.m_disabled)
        return;
    m_disabled = source.m_disabled;
    KeysChanged();
}

const JPH::Shape* MoppTreeShape::Build(bool moving) const
{
    return Give(collection->Jolt(moving));
}

const ExtendedMeshShape* MeshOf(const HavokShape* shape)
{
    if (const MoppTreeShape* const tree = AsTree(shape))
        shape = tree->collection;
    return shape && shape->type == kShapeExtendedMesh ? static_cast<const ExtendedMeshShape*>(shape) : nullptr;
}

ShapePath::ShapePath(const HavokShape* root, JPH::SubShapeID id, bool moving)
{
    levels[0] = Level{root, kNoKey};
    while (count < kMaxLevels && levels[count - 1].shape->IsContainer())
    {
        const HavokShape* const parent = levels[count - 1].shape;
        JPH::SubShapeID rest;
        const uint32_t key = parent->KeyOf(id, moving, &rest);
        const HavokShape* const child = key == kNoKey ? nullptr : parent->ChildShape(key, m_buffer);
        if (!child)
            break;
        levels[count++] = Level{child, key};
        id = rest;
    }
}

bool ShapePath::IsEnabled() const
{
    for (int32_t i = 1; i < count; ++i)
    {
        if (!levels[i - 1].shape->IsKeyEnabled(levels[i].key))
            return false;
    }
    return true;
}

void ShapeBox(const HavokShape* shape, const Matrix44& transform, float tolerance, Vec4* aabb)
{
    const JPH::Mat44 place = ToJolt(transform);
    JPH::AABox box;
    if (shape->type == kShapeSphere)
    {
        const JPH::Vec3 centre = place.GetTranslation();
        const JPH::Vec3 size = JPH::Vec3::sReplicate(shape->radius);
        box = JPH::AABox(centre - size, centre + size);
    }
    else if (shape->type == kShapeTriangle)
    {
        for (const Vec4& vertex : static_cast<const TriangleShape*>(shape)->vertices)
            box.Encapsulate(place * ToJolt(vertex));
        box.ExpandBy(JPH::Vec3::sReplicate(shape->radius));
    }
    else
    {
        const JPH::Shape* const jolt = shape->Jolt();
        box = jolt->GetWorldSpaceBounds(place.PreTranslated(jolt->GetCenterOfMass()), JPH::Vec3::sOne());
    }
    box.ExpandBy(JPH::Vec3::sReplicate(tolerance));
    aabb[0] = FromJolt(box.mMin);
    aabb[1] = FromJolt(box.mMax);
}
} // namespace physics

// 0x8292ACF0
void hkpSphereShape_ctor_8292ACF0(HavokSphereShape* shape, float radius)
{
    auto* const made = new (static_cast<void*>(shape)) physics::SphereShape(radius);
    made->memSizeAndFlags = 0;
}

// 0x8292EBD8
HavokReferencedObject* hkpCylinderShape_ctor(void* shape, const Vec4* vertexA, const Vec4* vertexB, float radius,
                                             float padding)
{
    return new (shape) physics::CylinderShape(*vertexA, *vertexB, radius, padding);
}

// 0x82934918
HavokReferencedObject* hkpBoxShape_ctor_2(void* shape, const Vec4* halfExtents, float radius)
{
    return new (shape) physics::BoxShape(*halfExtents, radius);
}

// 0x8292BA98
HavokReferencedObject* hkpCapsuleShape_ctor(void* shape, const Vec4& vertexA, const Vec4& vertexB, float radius)
{
    return new (shape) physics::CapsuleShape(vertexA, vertexB, radius);
}

HavokReferencedObject* Common_util_helper_8292B3A0(void* shape, HavokReferencedObject* child, const Vec4* translation)
{
    return new (shape) physics::ConvexTranslateShape(static_cast<const HavokShape*>(child), *translation);
}

HavokReferencedObject* hkpConvexTransformShape_ctor(void* shape, const void* child, const Matrix44* transform)
{
    return new (shape) physics::ConvexTransformShape(physics::AsShape(child), *transform);
}

HavokReferencedObject* hkpExtendedMeshShape_ctor_8292CC40(void* shape, float radius, int32_t keyBits)
{
    return new (shape) physics::ExtendedMeshShape(radius, keyBits);
}

void HavokExtendedMeshShape_AddTrianglesSubpart(HavokReferencedObject* shape, const HavokTrianglesSubpart* part)
{
    static_cast<physics::ExtendedMeshShape*>(shape)->AddTriangles(*part);
}

void* HavokExtendedMeshShape_Container(HavokReferencedObject* shape)
{
    return static_cast<HavokShape*>(shape);
}

// 0x8292D3E0. Bodies with triangles have Jolt take the hits on the edges between them out as it finds them.
void hkpExtendedMeshShape_computeWeldingInfo(HavokReferencedObject*, HavokReferencedObject*, int32_t) {}

const HavokMeshMaterial* hkpExtendedMeshShape_getMeshMaterial(const void* shape, uint32_t key)
{
    return static_cast<const physics::ExtendedMeshShape*>(physics::AsShape(shape))->MaterialOf(key);
}

int32_t HavokExtendedMesh_ShapeSubpartCount(const void* mesh)
{
    return static_cast<int32_t>(static_cast<const physics::ExtendedMeshShape*>(physics::AsShape(mesh))->shapes.size());
}

bool HavokExtendedMesh_ShapeSubpartPoint(const void* mesh, int32_t index, Vec4* point)
{
    const auto& part = static_cast<const physics::ExtendedMeshShape*>(physics::AsShape(mesh))
                           ->shapes[static_cast<std::size_t>(index)];
    if (part.shapes.empty())
        return false;
    *point = part.shapes[0]->Centre();
    return true;
}

uint32_t HavokExtendedMesh_ShapeSubpartKey(const void* mesh, int32_t index)
{
    return static_cast<const physics::ExtendedMeshShape*>(physics::AsShape(mesh))->ShapesKey(index);
}

// 0x82933A08
void hkpMoppCompilerInput_ctor(HavokMoppCompilerInput* input)
{
    *input = HavokMoppCompilerInput{};
}

// 0x82933ED0
HavokReferencedObject* hkpMoppUtility_buildCode(void*, const HavokMoppCompilerInput*, void*)
{
    auto* const code = new physics::MoppCode;
    code->memSizeAndFlags = sizeof(physics::MoppCode);
    code->referenceCount = 1;
    return code;
}

HavokReferencedObject* hkMoppBvTreeShapeBase_dtor_2(void* shape, HavokReferencedObject* shapes, HavokReferencedObject*)
{
    return new (shape) physics::MoppTreeShape(static_cast<const HavokShape*>(shapes));
}

void HavokMoppShape_RestoreCode(void* shape, const void* source)
{
    const physics::MoppTreeShape* const from = AsTree(physics::AsShape(source));
    if (from && AsTree(physics::AsShape(shape)))
        static_cast<physics::MoppTreeShape*>(static_cast<HavokShape*>(shape))->RestoreKeys(*from);
}

int32_t HavokShape_Type(const void* shape)
{
    return physics::AsShape(shape)->type;
}

Vec4 HavokShape_LowPoint(const void* shape)
{
    const HavokShape* const own = physics::AsShape(shape);
    return own->type == kShapeCapsule ? static_cast<const physics::CapsuleShape*>(own)->vertexB : own->Centre();
}

const void* HavokShape_MoppCollection(const void* shape)
{
    const physics::MoppTreeShape* const tree = AsTree(physics::AsShape(shape));
    return tree ? tree->collection : nullptr;
}

// The values the game's own list shape has right after its base.
const uint32_t* HavokShape_ObjectTable(const void* shape)
{
    static_assert(sizeof(HavokListShape) % alignof(const uint32_t*) == 0);
    const auto* const list = static_cast<const HavokListShape*>(physics::AsShape(shape));
    return *reinterpret_cast<const uint32_t* const*>(list + 1);
}

const Vec4* HavokTriangleShape_Vertices(const void* shape)
{
    return static_cast<const physics::TriangleShape*>(physics::AsShape(shape))->vertices;
}

const void* HavokShape_Vf5Mesh(const void* shape)
{
    return physics::MeshOf(physics::AsShape(shape));
}

const void* HavokShape_Container(const void* shape)
{
    const HavokShape* const own = physics::AsShape(shape);
    if (const physics::MoppTreeShape* const tree = AsTree(own))
        return tree->collection;
    return own->IsContainer() ? own : nullptr;
}

const void* HavokShapeContainer_ChildShape(const void* container, uint32_t key, void* buffer)
{
    return physics::AsShape(container)->ChildShape(key, buffer);
}

uint32_t HavokShape_FirstKey(const void* shape)
{
    return physics::AsShape(shape)->FirstKey();
}

uint32_t HavokShape_NextKey(const void* shape, uint32_t key)
{
    return physics::AsShape(shape)->NextKey(key);
}

void HavokShape_GetAabb(const void* shape, const Matrix44* transform, float tolerance, Vec4* aabb)
{
    physics::ShapeBox(physics::AsShape(shape), *transform, tolerance, aabb);
}

const void* HavokConvexTransformShape_Child(const void* shape)
{
    const HavokShape* const own = physics::AsShape(shape);
    if (own->type == kShapeConvexTranslate)
        return static_cast<const physics::ConvexTranslateShape*>(own)->child;
    return static_cast<const physics::ConvexTransformShape*>(own)->child;
}

Vec4 HavokConvexTranslateShape_Translation(const void* shape)
{
    return static_cast<const physics::ConvexTranslateShape*>(physics::AsShape(shape))->translation;
}

Matrix44 HavokConvexTransformShape_Transform(const void* shape)
{
    return static_cast<const physics::ConvexTransformShape*>(physics::AsShape(shape))->transform;
}

bool HavokConvexVerticesShape_Connectivity(const void* shape, HavokConvexConnectivity* out)
{
    const auto* const own = static_cast<const physics::ConvexVerticesShape*>(physics::AsShape(shape));
    if (!own->hasConnectivity)
        return false;
    out->faceVertices = own->faceVertices.data();
    out->faceVertexCounts = own->faceVertexCounts.data();
    out->faceCount = static_cast<int32_t>(own->faceVertexCounts.size());
    return true;
}

Vec4 HavokConvexVerticesShape_Vertex(const void* shape, uint16_t index)
{
    return static_cast<const physics::ConvexVerticesShape*>(physics::AsShape(shape))->vertices[index];
}

const Vec4* HavokConvexVerticesShape_Planes(const void* shape)
{
    return static_cast<const physics::ConvexVerticesShape*>(physics::AsShape(shape))->planes.data();
}
