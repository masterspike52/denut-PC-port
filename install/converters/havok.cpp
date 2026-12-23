#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <set>
#include <string_view>
#include <unordered_map>

#include "assets/types/havok_record.h"
#include "install/big_endian.h"
#include "install/converters/converters.h"
#include "install/glb.h"
#include "install/packfile.h"
#include "physics/ufloat8.h"

namespace install
{
namespace
{
using assets::Json;

constexpr uint32_t kIndicesPerTriangle = 3;
constexpr uint32_t kPointerBytes = 4;

struct MeshSize
{
    uint32_t triangles = 0;
    uint32_t vertices = 0;
};

Json Typed(std::string_view type)
{
    Json out = Json::Object();
    out.Set("type", Json::String(type));
    return out;
}

// Writes the objects of a packfile as JSON, each after those it refers to by their place in the list. The offsets are
// Havok 5.5's members'; what src/physics doesn't use is skipped by name, or has to be the value it always has.
class ObjectWriter
{
public:
    explicit ObjectWriter(Packfile& file_) : file(file_) {}

    const MeshSize& Mesh() const { return mesh; }

    bool Run(Json* out, std::string* why)
    {
        Object(file.Contents());
        for (const auto& [at, name] : file.Objects())
        {
            if (!file.Ok())
                break;
            if (!converted.contains(at))
            {
                // Jolt makes its own trees, a chain makes its own action, and hkx objects are the modeller's scene.
                if (name != "hkpMoppCode" && name != "hkpConstraintChainInstanceAction" && !name.starts_with("hkx"))
                    file.Fail(std::format("an object of the class {} that nothing leads to", name));
            }
            else if (const auto unread = file.Unread(at, file.EndOf(at)))
            {
                file.Fail(std::format("+0x{:X} of a {} is neither read nor skipped", *unread - at, name));
            }
        }
        if (!file.Ok())
        {
            *why = file.Problem();
            return false;
        }
        *out = Json::Array();
        for (Json& item : items)
            out->Add(std::move(item));
        return true;
    }

private:
    static constexpr int32_t kNone = -1;
    static constexpr int32_t kStarted = -2;

    // The object's place in the list, or kNone for null.
    int32_t Object(uint32_t at)
    {
        using Make = Json (ObjectWriter::*)(uint32_t);
        static const std::unordered_map<std::string_view, Make> kMakers = {
            {"hkpSphereShape", &ObjectWriter::Sphere},
            {"hkpCylinderShape", &ObjectWriter::Cylinder},
            {"hkpBoxShape", &ObjectWriter::Box},
            {"hkpConvexVerticesShape", &ObjectWriter::ConvexHull},
            {"hkpConvexTranslateShape", &ObjectWriter::Translated},
            {"hkpConvexTransformShape", &ObjectWriter::Transformed},
            {"hkpListShape", &ObjectWriter::List},
            {"hkpExtendedMeshShape", &ObjectWriter::ExtendedMesh},
            {"hkpMoppBvTreeShape", &ObjectWriter::MeshTree},
            {"hkpRigidBody", &ObjectWriter::RigidBody},
            {"hkpConstraintInstance", &ObjectWriter::Constraint},
            {"hkpBallAndSocketConstraintData", &ObjectWriter::BallSocket},
            {"hkpHingeConstraintData", &ObjectWriter::Hinge},
            {"hkpLimitedHingeConstraintData", &ObjectWriter::LimitedHinge},
            {"hkpPrismaticConstraintData", &ObjectWriter::Prismatic},
            {"hkpRagdollConstraintData", &ObjectWriter::Ragdoll},
            {"hkpRagdollLimitsData", &ObjectWriter::RagdollLimits},
            {"hkpPositionConstraintMotor", &ObjectWriter::PositionMotor},
            {"hkpVelocityConstraintMotor", &ObjectWriter::VelocityMotor},
            {"hkpSpringDamperConstraintMotor", &ObjectWriter::SpringDamperMotor},
            {"hkpPoweredChainData", &ObjectWriter::PoweredChainData},
            {"hkpConstraintChainInstance", &ObjectWriter::Chain},
            {"hkpPoweredChainMapper", &ObjectWriter::PoweredChainMapper},
            {"hkpPhysicsSystem", &ObjectWriter::PhysicsSystem},
            {"hkpPhysicsData", &ObjectWriter::PhysicsData},
            {"hkRootLevelContainer", &ObjectWriter::Container},
        };
        if (!at || !file.Ok())
            return kNone;
        if (const auto it = made.find(at); it != made.end())
        {
            if (it->second == kStarted)
                file.Fail("an object that leads back to itself");
            return it->second;
        }
        const auto maker = kMakers.find(file.ClassOf(at));
        if (maker == kMakers.end())
        {
            file.Fail(std::format("an object of the class \"{}\", which nothing converts", file.ClassOf(at)));
            return kNone;
        }
        made[at] = kStarted;
        Json item = (this->*maker->second)(at);
        items.push_back(std::move(item));
        converted.insert(at);
        return made[at] = static_cast<int32_t>(items.size() - 1);
    }

    static Json Reference(int32_t object)
    {
        return object < 0 ? Json() : Json::Unsigned(static_cast<uint32_t>(object));
    }
    Json Pointed(uint32_t at) { return Reference(Object(file.Pointer(at))); }

    Json Needed(uint32_t at)
    {
        const int32_t object = Object(file.Pointer(at));
        if (object < 0)
            file.Fail(std::format("the pointer at 0x{:X} is null", at));
        return Reference(object);
    }

    Json PointerList(uint32_t at)
    {
        Json out = Json::Array();
        const Packfile::Array array = file.List(at);
        for (uint32_t i = 0; i < array.count && file.Ok(); ++i)
            out.Add(Pointed(array.at + i * kPointerBytes));
        return out;
    }

    void Expect(uint32_t at, uint32_t bytes, uint32_t value)
    {
        const uint32_t found = bytes == 1 ? file.U8(at) : bytes == 2 ? file.U16(at) : file.U32(at);
        if (found != value)
            file.Fail(std::format("0x{:X} holds 0x{:x} instead of 0x{:x}", at, found, value));
    }

    Json Float(uint32_t at) { return Json::Float(file.F32(at)); }
    Json Unsigned(uint32_t at) { return Json::Unsigned(file.U32(at)); }
    Json Flag(uint32_t at) { return Json::Bool(file.U8(at) != 0); }
    Json Text(uint32_t at)
    {
        const auto text = file.Text(at);
        return text ? Json::String(*text) : Json();
    }

    Json Floats(uint32_t at, uint32_t count)
    {
        Json out = Json::Array();
        for (uint32_t i = 0; i < count; ++i)
            out.Add(Float(at + i * 4));
        return out;
    }

    // Its axes, then with four columns where it is. That one's fourth number is a 1, or nothing in particular.
    Json Frame(uint32_t at, uint32_t columns)
    {
        Json out = Json::Array();
        for (uint32_t i = 0; i < columns; ++i)
            out.Add(Floats(at + i * 16, 3));
        if (columns == 4)
            file.Skip(at + 0x3C, 4);
        return out;
    }

    // ---- Shapes

    Json Sphere(uint32_t at)
    {
        Json out = Typed("sphere");
        out.Set("radius", Float(at + 0x10));
        return out;
    }

    Json Cylinder(uint32_t at)
    {
        Expect(at + 0x18, 4, 0x3F4CCCCD); // 0.8, only for height fields
        file.Skip(at + 0x2C, 4);
        file.Skip(at + 0x3C, 4);
        file.Skip(at + 0x40, 0x20); // two directions square to its axis
        Json out = Typed("cylinder");
        out.Set("start", Floats(at + 0x20, 3));
        out.Set("end", Floats(at + 0x30, 3));
        out.Set("cylinderRadius", Float(at + 0x14));
        out.Set("radius", Float(at + 0x10));
        return out;
    }

    Json Box(uint32_t at)
    {
        file.Skip(at + 0x2C, 4);
        Json out = Typed("box");
        out.Set("halfExtents", Floats(at + 0x20, 3));
        out.Set("radius", Float(at + 0x10));
        return out;
    }

    Json ConvexHull(uint32_t at)
    {
        constexpr uint32_t kGroupBytes = 0x30; // four vertices: their x, their y, then their z
        file.Skip(at + 0x20, 0x20);            // its box
        const Packfile::Array groups = file.List(at + 0x40);
        const uint32_t count = file.U32(at + 0x4C);
        if (groups.count != (uint64_t{count} + 3) / 4)
            file.Fail(std::format("a hull of {} vertices in {} groups of four", count, groups.count));
        file.Skip(groups.at, file.Ok() ? groups.count * kGroupBytes : 0); // the last group is filled up
        Json vertices = Json::Array();
        for (uint32_t i = 0; i < count && file.Ok(); ++i)
        {
            const uint32_t x = groups.at + i / 4 * kGroupBytes + i % 4 * 4;
            Json vertex = Json::Array();
            for (uint32_t axis = 0; axis < 3; ++axis)
                vertex.Add(Float(x + axis * 16));
            vertices.Add(std::move(vertex));
        }

        const Packfile::Array planeList = file.List(at + 0x50);
        Json planes = Json::Array();
        for (uint32_t i = 0; i < planeList.count && file.Ok(); ++i)
            planes.Add(Floats(planeList.at + i * 16, 4));

        Json out = Typed("convexHull");
        out.Set("radius", Float(at + 0x10));
        out.Set("vertices", std::move(vertices));
        out.Set("planes", std::move(planes));
        const uint32_t connectivity = file.Pointer(at + 0x5C);
        out.Set("faces", connectivity ? Faces(connectivity, count) : Json());
        return out;
    }

    Json Faces(uint32_t at, uint32_t vertices)
    {
        Json out = Json::Array();
        if (file.ClassOf(at) != "hkpConvexVerticesConnectivity")
        {
            file.Fail("a hull's faces are of another class");
            return out;
        }
        converted.insert(at);
        const Packfile::Array corners = file.List(at + 0x08);
        const Packfile::Array counts = file.List(at + 0x14);
        uint32_t used = 0;
        for (uint32_t i = 0; i < counts.count && file.Ok(); ++i)
        {
            Json face = Json::Array();
            for (uint32_t left = file.U8(counts.at + i); left > 0; --left, ++used)
            {
                const uint32_t corner = used < corners.count ? file.U16(corners.at + used * 2) : vertices;
                if (corner >= vertices)
                    file.Fail("a hull's face has a corner that is no vertex");
                face.Add(Json::Unsigned(corner));
            }
            out.Add(std::move(face));
        }
        if (used != corners.count)
            file.Fail("a hull's faces have fewer corners than it lists");
        return out;
    }

    Json Translated(uint32_t at)
    {
        file.Skip(at + 0x10, 4); // the child's radius
        Json out = Typed("translated");
        out.Set("shape", Needed(at + 0x18));
        out.Set("translation", Floats(at + 0x20, 3));
        return out;
    }

    Json Transformed(uint32_t at)
    {
        file.Skip(at + 0x10, 4); // the child's radius
        Json out = Typed("transformed");
        out.Set("shape", Needed(at + 0x18));
        out.Set("transform", Frame(at + 0x20, 4));
        return out;
    }

    Json List(uint32_t at)
    {
        constexpr uint32_t kChildBytes = 0x10;
        constexpr uint32_t kSwitches = 256;
        const Packfile::Array array = file.List(at + 0x18);
        file.Skip(at + 0x30, 0x20); // its box
        if (array.count > kSwitches)
            file.Fail(std::format("a list of {} shapes, more than have a switch", array.count));
        Json children = Json::Array();
        for (uint32_t i = 0; i < array.count && file.Ok(); ++i)
        {
            const uint32_t from = array.at + i * kChildBytes;
            file.Skip(from + 0x0C, 4); // how many children it has
            Json child = Json::Object();
            child.Set("shape", Needed(from));
            child.Set("filterInfo", Unsigned(from + 0x04));
            child.Set("enabled", Json::Bool((file.U32(at + 0x50 + i / 32 * 4) >> (i % 32)) & 1));
            children.Add(std::move(child));
        }
        file.Skip(at + 0x50, kSwitches / 8);
        Json out = Typed("list");
        out.Set("children", std::move(children));
        return out;
    }

    Json ShapePart(uint32_t at)
    {
        Expect(at + 0x00, 1, 1); // a part of shapes
        Expect(at + 0x01, 1, 1);
        Expect(at + 0x0A, 2, 1);
        const Packfile::Array array = file.SimpleList(at + 0x10);
        Json shapes = Json::Array();
        for (uint32_t i = 0; i < array.count && file.Ok(); ++i)
            shapes.Add(Needed(array.at + i * kPointerBytes));
        const bool turned = file.U8(at + 0x19) != 0;
        const bool moved = file.U8(at + 0x18) != 0 || turned;
        file.Skip(at + 0x20, 0x20);
        Json out = Json::Object();
        out.Set("shapes", std::move(shapes));
        out.Set("translation", moved ? Floats(at + 0x30, 3) : Json());
        out.Set("rotation", turned ? Floats(at + 0x20, 4) : Json());
        return out;
    }

    // The chunk has the triangles; only their counts are here.
    Json TrianglePart(uint32_t at)
    {
        Expect(at + 0x01, 1, 1);
        Expect(at + 0x02, 2, 12);
        Expect(at + 0x08, 2, 1);
        file.Skip(at + 0x0A, 2);  // the count of its materials, which the chunk has too
        Expect(at + 0x18, 4, 12); // a vertex's bytes
        Expect(at + 0x34, 4, 6);  // a triangle's
        Expect(at + 0x38, 1, 1);  // 16-bit indices
        mesh = {file.U32(at + 0x10), file.U32(at + 0x1C)};
        Json out = Json::Object();
        out.Set("count", Json::Unsigned(mesh.triangles));
        out.Set("vertices", Json::Unsigned(mesh.vertices));
        return out;
    }

    Json ExtendedMesh(uint32_t at)
    {
        constexpr uint32_t kPartBytes = 0x40;
        file.Skip(at + 0x14, 1); // welding is off
        file.Skip(at + 0x2C, 4);
        file.Skip(at + 0x30, 0x20); // its box
        const Packfile::Array welding = file.List(at + 0x60);
        file.Skip(welding.at, welding.count * 2);
        file.Skip(at + 0x6C, 1);    // the kind of welding
        file.Skip(at + 0x70, 0x40); // room for a first part

        const Packfile::Array shapeList = file.SimpleList(at + 0x58);
        Json shapeParts = Json::Array();
        for (uint32_t i = 0; i < shapeList.count && file.Ok(); ++i)
            shapeParts.Add(ShapePart(shapeList.at + i * kPartBytes));
        const Packfile::Array triangleList = file.SimpleList(at + 0x50);
        if (triangleList.count > 1)
            file.Fail(std::format("a mesh of {} parts, where the asset has the triangles of one", triangleList.count));

        Json out = Typed("mesh");
        out.Set("radius", Float(at + 0xB0));
        out.Set("keyBits", Unsigned(at + 0x18));
        out.Set("scaling", Floats(at + 0x20, 3));
        out.Set("triangles", triangleList.count ? TrianglePart(triangleList.at) : Json());
        out.Set("shapeParts", std::move(shapeParts));
        return out;
    }

    Json MeshTree(uint32_t at)
    {
        if (file.ClassOf(file.Pointer(at + 0x10)) != "hkpMoppCode")
            file.Fail("a tree without its code");
        Json out = Typed("meshTree");
        out.Set("shape", Needed(at + 0x34));
        return out;
    }

    // ---- Bodies

    // The file has a body's place twice; the one that isn't kept has to agree.
    void CheckPlace(uint32_t at)
    {
        constexpr float kTurnTolerance = 1e-3f;
        constexpr float kPlaceTolerance = 1e-2f;
        const float x = file.F32(at + 0x150);
        const float y = file.F32(at + 0x154);
        const float z = file.F32(at + 0x158);
        const float w = file.F32(at + 0x15C);
        const float turned[3][3] = {
            {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},
            {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
            {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)},
        };
        for (uint32_t axis = 0; axis < 3; ++axis)
        {
            float placed = file.F32(at + 0x110 + axis * 4);
            for (uint32_t i = 0; i < 3; ++i)
            {
                const float column = file.F32(at + 0xE0 + i * 16 + axis * 4);
                if (!(std::fabs(column - turned[i][axis]) <= kTurnTolerance))
                    file.Fail("a body's rotation disagrees with its transform");
                placed += column * file.F32(at + 0x160 + i * 4);
            }
            for (const uint32_t centre : {0x120u, 0x130u})
            {
                if (!(std::fabs(placed - file.F32(at + centre + axis * 4)) <= kPlaceTolerance))
                    file.Fail("a body's centre of mass isn't where its transform puts it");
            }
        }
        file.Skip(at + 0xE0, 0x30);
        file.Skip(at + 0x11C, 4);
        file.Skip(at + 0x120, 0x30); // the centre of mass before and after a step, then the rotation before
    }

    Json RigidBody(uint32_t at)
    {
        constexpr uint32_t kPropertyBytes = 0x10;
        constexpr uint8_t kFixed = 7;
        Expect(at + 0x14, 4, 0xFFFFFFFF); // no shape key
        Expect(at + 0x28, 1, 1);          // an entity's
        file.Skip(at + 0x30, 0x20);       // the box it last had
        for (const uint32_t running : {0x5Cu, 0xA0u, 0xACu})
        {
            if (file.List(at + running).count)
                file.Fail("a body with the lists a simulation fills");
        }
        Expect(at + 0x94, 2, 0xFFFF);
        Expect(at + 0xC0, 4, 0xFFFFFFFF);
        Expect(at + 0xCA, 1, 3);
        Expect(at + 0xCB, 1, 1);
        Expect(at + 0xD9, 1, 15);
        Expect(at + 0xDA, 4, 0xC000C000);
        const uint8_t motionType = file.U8(at + 0xD8);
        Expect(at + 0x18E, 1, motionType == kFixed ? 1 : 2);
        file.Skip(at + 0x1EC, 2); // a quality it only has with a saved motion
        CheckPlace(at);
        for (uint32_t i = 0; i < 4; ++i)
        {
            if (!(file.F32(at + 0x190 + i * 4) >= 0.0f))
                file.Fail("a body of a negative mass");
        }

        Json out = Typed("rigidBody");
        out.Set("name", Text(at + 0x70));
        out.Set("shape", Pointed(at + 0x10));
        out.Set("motionType", Json::Unsigned(motionType));
        out.Set("quality", Json::Unsigned(file.U16(at + 0x2A)));
        out.Set("filterInfo", Unsigned(at + 0x2C));
        out.Set("responseType", Json::Unsigned(file.U8(at + 0x80)));
        out.Set("contactCallbackDelay", Json::Unsigned(file.U16(at + 0x96)));
        out.Set("position", Floats(at + 0x110, 3));
        out.Set("rotation", Floats(at + 0x150, 4));
        out.Set("centerOfMass", Floats(at + 0x160, 3));
        out.Set("inverseMass", Float(at + 0x19C));
        out.Set("inverseInertia", Floats(at + 0x190, 3));
        out.Set("linearVelocity", Floats(at + 0x1A0, 3));
        out.Set("angularVelocity", Floats(at + 0x1B0, 3));
        out.Set("linearDamping", Float(at + 0x184));
        out.Set("angularDamping", Float(at + 0x188));
        out.Set("maxLinearVelocity", Json::Float(physics::kUFloat8[file.U8(at + 0x18C)]));
        out.Set("maxAngularVelocity", Json::Float(physics::kUFloat8[file.U8(at + 0x18D)]));
        out.Set("friction", Float(at + 0x84));
        out.Set("restitution", Float(at + 0x88));
        out.Set("allowedPenetration", Float(at + 0x58));
        out.Set("objectRadius", Float(at + 0x180));
        Json properties = Json::Array();
        const Packfile::Array array = file.List(at + 0x74);
        for (uint32_t i = 0; i < array.count && file.Ok(); ++i)
        {
            const uint32_t from = array.at + i * kPropertyBytes;
            Expect(from + 0x04, 4, 0xCDCDCDCD); // padding
            Json property = Json::Object();
            property.Set("key", Unsigned(from));
            property.Set("value", Json::Unsigned(file.U64(from + 0x08)));
            properties.Add(std::move(property));
        }
        out.Set("properties", std::move(properties));
        return out;
    }

    // ---- Constraints. Their data are made of atoms, each with its kind first.

    Json Constraint(uint32_t at)
    {
        Json out = Typed("constraint");
        out.Set("name", Text(at + 0x20));
        out.Set("data", Needed(at + 0x0C));
        Json bodies = Json::Array();
        bodies.Add(Pointed(at + 0x14));
        bodies.Add(Pointed(at + 0x18));
        out.Set("bodies", std::move(bodies));
        out.Set("priority", Json::Unsigned(file.U8(at + 0x1C)));
        out.Set("wantRuntime", Flag(at + 0x1D));
        return out;
    }

    Json BallSocket(uint32_t at)
    {
        Expect(at + 0x10, 2, 3);
        Expect(at + 0x40, 2, 5);
        Json out = Typed("ballSocket");
        out.Set("pivotA", Floats(at + 0x20, 3));
        out.Set("pivotB", Floats(at + 0x30, 3));
        return out;
    }

    Json Framed(std::string_view type, uint32_t at)
    {
        Expect(at + 0x10, 2, 2);
        Json out = Typed(type);
        out.Set("frameA", Frame(at + 0x20, 4));
        out.Set("frameB", Frame(at + 0x60, 4));
        return out;
    }

    // Its switch, then its least and greatest and with a tau that; the prismatic has none.
    Json Limit(uint32_t enabled, uint32_t values, bool hasTau = true)
    {
        Json out = Json::Object();
        out.Set("enabled", Flag(enabled));
        out.Set("min", Float(values));
        out.Set("max", Float(values + 0x04));
        if (hasTau)
            out.Set("tau", Float(values + 0x08));
        return out;
    }

    Json Hinge(uint32_t at)
    {
        Expect(at + 0xA0, 2, 12);
        Expect(at + 0xA4, 2, 5);
        return Framed("hinge", at);
    }

    Json LimitedHinge(uint32_t at)
    {
        Expect(at + 0xA0, 2, 18);
        file.Skip(at + 0xA4, 6); // where its runtime is
        Expect(at + 0xB4, 2, 17);
        Expect(at + 0xB8, 1, 1);
        Expect(at + 0xC0, 2, 14);
        Expect(at + 0xD0, 2, 12);
        Expect(at + 0xD4, 2, 5);
        Json out = Framed("limitedHinge", at);
        out.Set("motorEnabled", Flag(at + 0xA2));
        out.Set("targetAngle", Float(at + 0xAC));
        out.Set("motor", Pointed(at + 0xB0));
        out.Set("frictionEnabled", Flag(at + 0xB6));
        out.Set("maxFrictionTorque", Float(at + 0xBC));
        out.Set("limit", Limit(at + 0xC2, at + 0xC4));
        return out;
    }

    Json Prismatic(uint32_t at)
    {
        Expect(at + 0xA0, 2, 11);
        file.Skip(at + 0xA4, 4); // where its runtime is
        Expect(at + 0xB0, 2, 10);
        Expect(at + 0xB8, 2, 13);
        Expect(at + 0xBB, 1, 3);
        Expect(at + 0xBC, 2, 7);
        Expect(at + 0xBE, 1, 1);
        Expect(at + 0xC0, 2, 7);
        Expect(at + 0xC2, 1, 2);
        Expect(at + 0xC4, 2, 9);
        Json out = Framed("prismatic", at);
        out.Set("motorEnabled", Flag(at + 0xA2));
        out.Set("targetPosition", Float(at + 0xA8));
        out.Set("motor", Pointed(at + 0xAC));
        out.Set("frictionEnabled", Flag(at + 0xB2));
        out.Set("maxFrictionForce", Float(at + 0xB4));
        out.Set("limit", Limit(at + 0xC6, at + 0xC8, false));
        return out;
    }

    // The three limits' atoms. The cone's and the planes' are of one kind and differ in the axes they measure.
    void RagdollAngles(Json* out, uint32_t twist, uint32_t cone, uint32_t planes)
    {
        Expect(twist + 0x00, 2, 15);
        Expect(twist + 0x04, 1, 1);
        Expect(cone + 0x00, 2, 16);
        file.Skip(cone + 0x06, 1);
        Expect(planes + 0x00, 2, 16);
        Expect(planes + 0x04, 1, 1);
        Expect(planes + 0x05, 1, 1);
        out->Set("twist", Limit(twist + 0x02, twist + 0x08));
        out->Set("cone", Limit(cone + 0x02, cone + 0x08));
        out->Set("planes", Limit(planes + 0x02, planes + 0x08));
    }

    Json Ragdoll(uint32_t at)
    {
        Expect(at + 0xA0, 2, 19);
        file.Skip(at + 0xA4, 4); // where its runtime is
        Expect(at + 0xF0, 2, 17);
        Expect(at + 0xF4, 1, 3);
        Expect(at + 0x138, 2, 5);
        Json out = Framed("ragdoll", at);
        out.Set("motorsEnabled", Flag(at + 0xA2));
        out.Set("target", Frame(at + 0xB0, 3));
        Json motors = Json::Array();
        for (uint32_t i = 0; i < 3; ++i)
            motors.Add(Pointed(at + 0xE0 + i * kPointerBytes));
        out.Set("motors", std::move(motors));
        out.Set("frictionEnabled", Flag(at + 0xF2));
        out.Set("maxFrictionTorque", Float(at + 0xF8));
        RagdollAngles(&out, at + 0xFC, at + 0x110, at + 0x124);
        return out;
    }

    Json RagdollLimits(uint32_t at)
    {
        Expect(at + 0x10, 2, 4);
        Json out = Typed("ragdollLimits");
        out.Set("rotationA", Frame(at + 0x20, 3));
        out.Set("rotationB", Frame(at + 0x50, 3));
        RagdollAngles(&out, at + 0x80, at + 0x94, at + 0xA8);
        return out;
    }

    Json Motor(std::string_view type, uint32_t at, uint32_t kind)
    {
        Expect(at + 0x08, 1, kind);
        Json out = Typed(type);
        out.Set("minForce", Float(at + 0x0C));
        out.Set("maxForce", Float(at + 0x10));
        return out;
    }

    Json PositionMotor(uint32_t at)
    {
        Json out = Motor("positionMotor", at, 1);
        out.Set("tau", Float(at + 0x14));
        out.Set("damping", Float(at + 0x18));
        out.Set("proportionalRecoveryVelocity", Float(at + 0x1C));
        out.Set("constantRecoveryVelocity", Float(at + 0x20));
        return out;
    }

    Json VelocityMotor(uint32_t at)
    {
        Json out = Motor("velocityMotor", at, 2);
        out.Set("tau", Float(at + 0x14));
        out.Set("velocityTarget", Float(at + 0x18));
        out.Set("useVelocityTargetFromConstraintTargets", Flag(at + 0x1C));
        return out;
    }

    Json SpringDamperMotor(uint32_t at)
    {
        Json out = Motor("springDamperMotor", at, 3);
        out.Set("springConstant", Float(at + 0x14));
        out.Set("springDamping", Float(at + 0x18));
        return out;
    }

    // ---- Chains

    // How many links the chain data at that place in the list has.
    uint64_t LinksOf(int32_t data) const
    {
        const Json* const links = data < 0 ? nullptr : items[static_cast<size_t>(data)].Find("links");
        return links ? links->Count() : 0;
    }

    Json PoweredChainData(uint32_t at)
    {
        constexpr uint32_t kLinkBytes = 0x50;
        Expect(at + 0x0C, 2, 1);
        if (file.Pointer(at + 0x14) != at)
            file.Fail("a chain's atom is of another chain");
        const Packfile::Array array = file.List(at + 0x18);
        Json links = Json::Array();
        for (uint32_t i = 0; i < array.count && file.Ok(); ++i)
        {
            const uint32_t from = array.at + i * kLinkBytes;
            Json link = Json::Object();
            link.Set("pivotA", Floats(from + 0x00, 3));
            link.Set("pivotB", Floats(from + 0x10, 3));
            link.Set("targetA", Floats(from + 0x20, 4));
            link.Set("targetB", Floats(from + 0x30, 4));
            Json motors = Json::Array();
            for (uint32_t axis = 0; axis < 3; ++axis)
                motors.Add(Pointed(from + 0x40 + axis * kPointerBytes));
            link.Set("motors", std::move(motors));
            link.Set("switchBodies", Flag(from + 0x4C));
            links.Add(std::move(link));
        }
        Json out = Typed("poweredChainData");
        out.Set("tau", Float(at + 0x24));
        out.Set("damping", Float(at + 0x28));
        out.Set("cfmLinAdd", Float(at + 0x2C));
        out.Set("cfmLinMul", Float(at + 0x30));
        out.Set("cfmAngAdd", Float(at + 0x34));
        out.Set("cfmAngMul", Float(at + 0x38));
        out.Set("maxErrorDistance", Float(at + 0x3C));
        out.Set("links", std::move(links));
        return out;
    }

    Json Chain(uint32_t at)
    {
        Expect(at + 0x1C, 1, 1); // the priority
        const int32_t data = Object(file.Pointer(at + 0x0C));
        const Packfile::Array array = file.List(at + 0x2C);
        if (array.count < 2 || LinksOf(data) + 1 != array.count)
            file.Fail(std::format("a chain of {} bodies with {} links", array.count, LinksOf(data)));
        Json bodies = Json::Array();
        for (uint32_t i = 0; i < array.count && file.Ok(); ++i)
        {
            const uint32_t body = file.Pointer(array.at + i * kPointerBytes);
            if (i < 2 && file.Pointer(at + 0x14 + i * kPointerBytes) != body)
                file.Fail("a chain's pair isn't its first two bodies");
            bodies.Add(Reference(Object(body)));
        }
        if (file.ClassOf(file.Pointer(at + 0x38)) != "hkpConstraintChainInstanceAction")
            file.Fail("a chain without its action");
        Json out = Typed("chain");
        out.Set("data", Reference(data));
        out.Set("bodies", std::move(bodies));
        return out;
    }

    Json PoweredChainMapper(uint32_t at)
    {
        constexpr uint32_t kLinkBytes = 0x0C;
        constexpr uint32_t kTargetBytes = 0x08;
        const Packfile::Array linkList = file.List(at + 0x08);
        const Packfile::Array targetList = file.List(at + 0x14);
        Json links = Json::Array();
        for (uint32_t i = 0; i < linkList.count && file.Ok(); ++i)
        {
            const uint32_t from = linkList.at + i * kLinkBytes;
            if (uint64_t{file.U32(from)} + file.U32(from + 0x04) > targetList.count)
                file.Fail("a mapper's link past its targets");
            Json link = Json::Object();
            link.Set("firstTarget", Unsigned(from));
            link.Set("targetCount", Unsigned(from + 0x04));
            link.Set("limits", Pointed(from + 0x08));
            links.Add(std::move(link));
        }
        Json targets = Json::Array();
        for (uint32_t i = 0; i < targetList.count && file.Ok(); ++i)
        {
            const uint32_t from = targetList.at + i * kTargetBytes;
            const int32_t data = Object(file.Pointer(from));
            if (file.U32(from + 0x04) >= LinksOf(data))
                file.Fail("a mapper's target past its chain's links");
            Json target = Json::Object();
            target.Set("chainData", Reference(data));
            target.Set("link", Unsigned(from + 0x04));
            targets.Add(std::move(target));
        }
        Json out = Typed("poweredChainMapper");
        out.Set("links", std::move(links));
        out.Set("targets", std::move(targets));
        out.Set("chains", PointerList(at + 0x20));
        return out;
    }

    // ---- What holds the rest

    Json PhysicsSystem(uint32_t at)
    {
        if (file.List(at + 0x20).count || file.List(at + 0x2C).count)
            file.Fail("a system with actions or phantoms");
        Json out = Typed("physicsSystem");
        out.Set("name", Text(at + 0x38));
        out.Set("active", Flag(at + 0x40));
        out.Set("bodies", PointerList(at + 0x08));
        out.Set("constraints", PointerList(at + 0x14));
        return out;
    }

    Json PhysicsData(uint32_t at)
    {
        Json out = Typed("physicsData");
        out.Set("systems", PointerList(at + 0x0C));
        return out;
    }

    // Named objects with their classes, by which the game looks them up. A scene is null: the game never asks for it.
    Json Container(uint32_t at)
    {
        constexpr uint32_t kVariantBytes = 0x10;
        const Packfile::Array array = file.SimpleList(at);
        Json variants = Json::Array();
        for (uint32_t i = 0; i < array.count && file.Ok(); ++i)
        {
            const uint32_t from = array.at + i * kVariantBytes;
            const uint32_t object = file.Pointer(from + 0x08);
            file.Pointer(from + 0x0C); // its hkClass
            const std::string_view name = file.ClassOf(object);
            if (file.Text(from + 0x04) != name)
                file.Fail("a variant's object is of another class than it says");
            Json variant = Json::Object();
            variant.Set("name", Text(from));
            variant.Set("class", Json::String(name));
            variant.Set("object", name == "hkxScene" ? Json() : Reference(Object(object)));
            variants.Add(std::move(variant));
        }
        Json out = Typed("container");
        out.Set("variants", std::move(variants));
        return out;
    }

    Packfile& file;
    MeshSize mesh;
    std::vector<Json> items;
    std::unordered_map<uint32_t, int32_t> made; // each object's place in the list
    std::set<uint32_t> converted;
};

// The asset for the record's visitor: what is taken here is zero to it, and the pointers to that are null.
class RecordPart final : public assets::RecordSource
{
public:
    explicit RecordPart(const SourceAsset& asset_) : asset(asset_)
    {
        const auto whole = asset.Region(0);
        data.assign(whole.begin(), whole.end());
    }

    std::span<const uint8_t> Region(uint32_t region) const override
    {
        return region ? asset.Region(region) : std::span<const uint8_t>(data);
    }

    bool Pointer(uint32_t region, uint32_t offset, Target* out) const override
    {
        return (region || !taken.contains(offset)) && asset.Pointer(region, offset, out);
    }

    uint32_t U32(uint32_t at) const
    {
        const auto whole = asset.Region(0);
        return at <= whole.size() && whole.size() - at >= 4 ? BigU32(&whole[at]) : 0;
    }

    // Where a pointer in the asset leads, 0 for null.
    uint32_t Follow(uint32_t slot) const
    {
        Target target;
        return asset.Pointer(0, slot, &target) && !target.region ? target.offset : 0;
    }

    // The bytes a pointer leads to, or nothing when they aren't all there.
    std::optional<std::span<const uint8_t>> Take(uint32_t slot, uint64_t size)
    {
        const uint32_t at = Follow(slot);
        if (!at || at > data.size() || size > data.size() - at)
            return std::nullopt;
        taken.insert(slot);
        std::fill_n(data.begin() + slot, kPointerBytes, uint8_t{0});
        std::fill_n(data.begin() + at, size, uint8_t{0});
        return asset.Region(0).subspan(at, static_cast<size_t>(size));
    }

    // The same with their size after the pointer, which can't be 0.
    std::optional<std::span<const uint8_t>> TakeSized(uint32_t slot)
    {
        const uint32_t size = U32(slot + kPointerBytes);
        const auto bytes = size ? Take(slot, size) : std::nullopt;
        if (bytes)
            std::fill_n(data.begin() + slot + kPointerBytes, 4, uint8_t{0});
        return bytes;
    }

private:
    const SourceAsset& asset;
    std::vector<uint8_t> data;
    std::set<uint32_t> taken;
};

class HavokWriter
{
public:
    explicit HavokWriter(const SourceAsset& asset_) : asset(asset_), record(asset_) {}

    bool Run(std::vector<Output>* out, std::string* why)
    {
        constexpr uint32_t kChunkEntryBytes = 8; // HavokAssetChunk
        const uint32_t count = record.U32(4);
        const uint32_t table = record.Follow(0);
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint64_t entry = table + uint64_t{i} * kChunkEntryBytes;
            if (entry + kChunkEntryBytes > record.Region(0).size())
            {
                *why = "a chunk table past the asset's end";
                return false;
            }
            const auto at = static_cast<uint32_t>(entry);
            if (!Chunk(record.U32(at), record.Follow(at + 4), why))
                return false;
        }

        Json data;
        assets::Codec codec(record, &data, asset.Id());
        assets::VisitHavok(codec, 0);
        codec.CheckCoverage();
        if (!codec.Ok())
        {
            *why = codec.Problem();
            return false;
        }
        Json document = Json::Object();
        document.Set("asset", Json::String(std::format("0x{:08x}", asset.Id())));
        document.Set("type", Json::String("havok"));
        document.Set("size", Json::Unsigned(codec.Size()));
        document.Set("data", std::move(data));
        document.Set("physics", std::move(physics));
        out->push_back({".json", TextBytes(document.Dump())});
        if (!mesh.empty())
            out->push_back({".glb", std::move(mesh)});
        return true;
    }

private:
    // The packfiles and the mesh of a chunk; the visitor has the rest, and fails on a type it doesn't know.
    bool Chunk(uint32_t type, uint32_t at, std::string* why)
    {
        switch (type)
        {
        case 0:
            return MeshChunk(type, at, "hkpExtendedMeshShape", why);
        case 1:
            return MeshChunk(type, at, "hkpMoppBvTreeShape", why);
        case 3:
            return ShapesChunk(type, at, why);
        case 4: // any kind of shape
            return AddSized(type, at, {}, why);
        case 5:
            return AddSized(type, at, "hkRootLevelContainer", why);
        case 6:
            return AddSized(type, at, "hkpPhysicsData", why) && AddSized(type, at + 8, "hkpPhysicsSystem", why);
        default:
            return true;
        }
    }

    bool Add(uint32_t type, std::span<const uint8_t> bytes, std::string_view contents, MeshSize* size,
             std::string* why)
    {
        Packfile file(bytes);
        if (!file.Parse(why))
            return false;
        if (!contents.empty() && file.ContentsClass() != contents)
        {
            *why = std::format("chunk {} holds a {}", type, file.ContentsClass());
            return false;
        }
        ObjectWriter writer(file);
        Json objects;
        if (!writer.Run(&objects, why))
            return false;
        if (size)
        {
            *size = writer.Mesh();
        }
        else if (writer.Mesh().triangles)
        {
            *why = "triangles in a chunk that has none for them";
            return false;
        }
        Json part = Json::Object();
        part.Set("chunk", Json::Unsigned(type));
        part.Set("objects", std::move(objects));
        physics.Add(std::move(part));
        return true;
    }

    bool AddSized(uint32_t type, uint32_t slot, std::string_view contents, std::string* why, MeshSize* size = nullptr)
    {
        const auto bytes = record.TakeSized(slot);
        if (!bytes)
        {
            *why = std::format("chunk {} has no packfile", type);
            return false;
        }
        return Add(type, *bytes, contents, size, why);
    }

    // Some shapes back to back, with the offset of each.
    bool ShapesChunk(uint32_t type, uint32_t at, std::string* why)
    {
        const uint32_t count = record.U32(at + 0x0C);
        const auto offsets = record.Take(at + 0x10, uint64_t{count} * 4);
        const auto sizes = record.Take(at + 0x14, uint64_t{count} * 4);
        const auto shapes = record.TakeSized(at);
        *why = "a shape of another size than the chunk's offsets leave it";
        if (!offsets || !sizes || !shapes)
            return false;
        uint32_t before = 0; // where the shape before starts
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t start = BigU32(&(*offsets)[i * 4]);
            const uint64_t end = i + 1 < count ? BigU32(&(*offsets)[(i + 1) * 4]) : shapes->size();
            // The sizes count from the shape before, except the first's; reading too much never hurt the Xbox.
            if (start >= end || end > shapes->size() || BigU32(&(*sizes)[i * 4]) != end - (i ? before : start))
                return false;
            std::string problem;
            if (!Add(type, shapes->subspan(start, static_cast<size_t>(end - start)), "hkpConvexVerticesShape", nullptr,
                     &problem))
            {
                *why = std::move(problem);
                return false;
            }
            before = start;
        }
        why->clear();
        return true;
    }

    bool MeshChunk(uint32_t type, uint32_t at, std::string_view contents, std::string* why)
    {
        MeshSize size;
        if (!AddSized(type, at, contents, why, &size))
            return false;
        const uint32_t indexCount = record.U32(at + 0x0C);
        const uint32_t vertexCount = record.U32(at + 0x14);
        if (indexCount % kIndicesPerTriangle || size.triangles != indexCount / kIndicesPerTriangle ||
            size.vertices != vertexCount)
        {
            *why = "a mesh's shape and chunk differ in their triangles";
            return false;
        }
        if (!indexCount)
            return true;
        if (!mesh.empty())
        {
            *why = "two meshes";
            return false;
        }
        const auto indexBytes = record.Take(at + 0x08, uint64_t{indexCount} * 2);
        const auto vertexBytes = record.Take(at + 0x10, uint64_t{vertexCount} * 12);
        *why = "a triangle without its vertices";
        if (!indexBytes || !vertexBytes)
            return false;
        std::vector<uint16_t> indices(indexCount);
        for (uint32_t i = 0; i < indexCount; ++i)
        {
            indices[i] = BigU16(&(*indexBytes)[size_t{i} * 2]);
            if (indices[i] >= vertexCount)
                return false;
        }
        std::vector<float> vertices(size_t{vertexCount} * 3);
        for (size_t i = 0; i < vertices.size(); ++i)
        {
            vertices[i] = BigF32(&(*vertexBytes)[i * 4]);
            if (!std::isfinite(vertices[i]))
                return false;
        }
        why->clear();
        WriteMesh(vertices, indices);
        return true;
    }

    // One primitive. The game's shape keys count its triangles, so they stay in their order.
    void WriteMesh(std::span<const float> vertices, std::span<const uint16_t> indices)
    {
        GlbWriter glb;
        Json attributes = Json::Object();
        attributes.Set("POSITION", Json::Unsigned(glb.AddBounded(vertices, 3, GlbWriter::Target::Vertices)));
        Json primitive = Json::Object();
        primitive.Set("attributes", std::move(attributes));
        primitive.Set("indices", Json::Unsigned(glb.Add(indices, 1, GlbWriter::Target::Indices)));

        Json document = Json::Object();
        Json& about = document.Set("asset", Json::Object());
        about.Set("version", Json::String("2.0"));
        about.Set("generator", Json::String("denut_install"));
        document.Set("scene", Json::Unsigned(0));
        document.Set("scenes", Json::Array()).Add(Json::Object()).Set("nodes", Json::Array()).Add(Json::Unsigned(0));
        document.Set("nodes", Json::Array()).Add(Json::Object()).Set("mesh", Json::Unsigned(0));
        document.Set("meshes", Json::Array())
            .Add(Json::Object())
            .Set("primitives", Json::Array())
            .Add(std::move(primitive));
        mesh = glb.Finish(std::move(document));
    }

    const SourceAsset& asset;
    RecordPart record;
    Json physics = Json::Array();
    std::vector<uint8_t> mesh; // the .glb, empty without one
};
} // namespace

// The record, then for each packfile in it the Havok objects it holds. A mesh's triangles go in a .glb beside it.
bool ConvertHavok(const SourceAsset& asset, std::vector<Output>* out, std::string* why)
{
    return HavokWriter(asset).Run(out, why);
}
} // namespace install
