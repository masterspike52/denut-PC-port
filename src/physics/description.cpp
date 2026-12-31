#include "physics/description.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "assets/json.h"
#include "physics/bodies.h"
#include "physics/constraint_data.h"
#include "physics/constraints.h"
#include "physics/shapes.h"

HavokClass g_convexVerticesShapeClass{"hkpConvexVerticesShape"};
HavokClass g_extendedMeshShapeClass{"hkpExtendedMeshShape"};
HavokClass g_listShapeClass{"hkpListShape"};
HavokClass g_moppTreeShapeClass{"hkpMoppBvTreeShape"};
HavokClass g_physicsDataClass{"hkpPhysicsData"};
HavokClass g_poweredChainMapperClass{"hkpPoweredChainMapper"};
HavokClass g_vehicleInstanceClass{"hkpVehicleInstance"};

namespace
{
using assets::Json;
using physics::ConstraintMotor;
using physics::RigidBody;

class DescribedObject : public HavokObject
{
public:
    DescribedObject() { referenceCount = 1; }
    static void* operator new(std::size_t size) { return physics::Allocate(size); }
    static void operator delete(void* p) { physics::Free(p); }
};

// Owns all the objects of a text, which aren't counted themselves, as hkPackfileData does.
class Owner final : public DescribedObject
{
public:
    Owner() { memSizeAndFlags = sizeof(Owner); }
    Owner(const Owner&) = delete;
    Owner& operator=(const Owner&) = delete;
    ~Owner() override
    {
        // The last made go first, as an object comes after all it points to.
        for (; !objects.empty(); objects.pop_back())
            delete objects.back();
        for (char* const text : texts)
            physics::Free(text);
    }

    std::vector<HavokReferencedObject*> objects;
    std::vector<char*> texts; // their names
};

// hkpPhysicsData
class PhysicsData final : public DescribedObject
{
public:
    std::vector<HavokReferencedObject*> systems;
};

// hkRootLevelContainer
class RootContainer final : public DescribedObject
{
public:
    struct Variant
    {
        const char* className;
        HavokReferencedObject* object;
    };
    std::vector<Variant> variants;
};

class OwnedSystem final : public HavokPhysicsSystemBase
{
public:
    static void* operator new(std::size_t size) { return physics::Allocate(size); }
    static void operator delete(void* p) { physics::Free(p); }
};

class OwnedChain final : public HavokConstraintChainInstance
{
public:
    using HavokConstraintChainInstance::HavokConstraintChainInstance;
    static void* operator new(std::size_t size) { return physics::Allocate(size); }
    static void operator delete(void* p) { physics::Free(p); }
};

float Inverse(float value)
{
    return value != 0.0f ? 1.0f / value : 0.0f;
}

// Fills an array that is still empty.
template <typename T>
void Fill(HavokArray* array, const std::vector<T>& items)
{
    if (items.empty())
        return;
    const auto count = static_cast<int32_t>(items.size());
    hkArrayUtil__reserve(array, count, static_cast<int32_t>(sizeof(T)));
    std::copy(items.begin(), items.end(), static_cast<T*>(array->data));
    array->size = count;
}

// Makes the native object for each of a text's. They come after those they refer to by their place in the list.
class Builder
{
public:
    explicit Builder(Owner* owner) : m_owner(owner) {}

    // The last object, or null when one isn't what the converter writes or the last isn't of the type asked for.
    HavokReferencedObject* Run(const Json& objects, std::string_view type)
    {
        using Make = HavokReferencedObject* (Builder::*)(const Json&);
        static const std::unordered_map<std::string_view, Make> kMakers = {
            {"sphere", &Builder::Sphere},
            {"cylinder", &Builder::Cylinder},
            {"box", &Builder::Box},
            {"convexHull", &Builder::ConvexHull},
            {"translated", &Builder::Translated},
            {"transformed", &Builder::Transformed},
            {"list", &Builder::List},
            {"mesh", &Builder::Mesh},
            {"meshTree", &Builder::MeshTree},
            {"rigidBody", &Builder::Body},
            {"constraint", &Builder::Constraint},
            {"ballSocket", &Builder::BallSocket},
            {"hinge", &Builder::Hinge},
            {"limitedHinge", &Builder::LimitedHinge},
            {"prismatic", &Builder::Prismatic},
            {"ragdoll", &Builder::Ragdoll},
            {"ragdollLimits", &Builder::RagdollLimits},
            {"positionMotor", &Builder::PositionMotor},
            {"velocityMotor", &Builder::VelocityMotor},
            {"springDamperMotor", &Builder::SpringDamperMotor},
            {"poweredChainData", &Builder::PoweredChainData},
            {"chain", &Builder::Chain},
            {"poweredChainMapper", &Builder::PoweredChainMapper},
            {"physicsSystem", &Builder::System},
            {"physicsData", &Builder::Data},
            {"container", &Builder::Container},
        };
        if (objects.GetKind() != Json::Kind::Array || !objects.Count())
            return nullptr;
        if (!type.empty() && Member(objects.At(objects.Count() - 1), "type").Text() != type)
            return nullptr;
        for (std::size_t i = 0; i < objects.Count(); ++i)
        {
            const Json& object = objects.At(i);
            const auto maker = kMakers.find(Member(object, "type").Text());
            HavokReferencedObject* const made = maker == kMakers.end() ? nullptr : (this->*maker->second)(object);
            if (!made || !m_ok)
                return nullptr;
            m_made.push_back(made);
        }
        return m_made.back();
    }

private:
    // ---- Values. A missing one, or one of another kind, turns m_ok off.

    const Json& Member(const Json& object, std::string_view name)
    {
        static const Json kNull;
        const Json* const member = object.Find(name);
        m_ok &= member != nullptr;
        return member ? *member : kNull;
    }

    const Json& Items(const Json& object, std::string_view name)
    {
        const Json& list = Member(object, name);
        m_ok &= list.GetKind() == Json::Kind::Array;
        return list;
    }

    float Number(const Json& value)
    {
        float out = 0.0f;
        m_ok &= value.GetFloat(&out);
        return out;
    }
    float Float(const Json& object, std::string_view name) { return Number(Member(object, name)); }

    uint64_t Whole(const Json& value, uint64_t most)
    {
        uint64_t out = 0;
        m_ok &= value.GetUnsigned(&out) && out <= most;
        return m_ok ? out : 0;
    }
    uint32_t Unsigned(const Json& object, std::string_view name, uint32_t most = UINT32_MAX)
    {
        return static_cast<uint32_t>(Whole(Member(object, name), most));
    }

    bool Flag(const Json& object, std::string_view name)
    {
        bool out = false;
        m_ok &= Member(object, name).GetBool(&out);
        return out;
    }

    // Three numbers and the w to give them, or all four.
    Vec4 Vector(const Json& value, float w)
    {
        m_ok &= value.GetKind() == Json::Kind::Array && value.Count() == 3;
        return m_ok ? Vec4{Number(value.At(0)), Number(value.At(1)), Number(value.At(2)), w} : Vec4{};
    }
    Vec4 Vector(const Json& value)
    {
        m_ok &= value.GetKind() == Json::Kind::Array && value.Count() == 4;
        return m_ok ? Vec4{Number(value.At(0)), Number(value.At(1)), Number(value.At(2)), Number(value.At(3))} : Vec4{};
    }

    // Three axes, then with a fourth where it is.
    Matrix44 Frame(const Json& object, std::string_view name, std::size_t columns = 4)
    {
        Matrix44 out = physics::kIdentityFrame;
        const Json& list = Items(object, name);
        m_ok &= list.Count() == columns;
        for (std::size_t i = 0; m_ok && i < columns; ++i)
            out.r[i] = Vector(list.At(i), i == 3 ? 1.0f : 0.0f);
        return out;
    }

    // A copy that lives as long as the objects; null for null.
    const char* Text(const Json& object, std::string_view name)
    {
        const Json& value = Member(object, name);
        if (value.IsNull())
            return nullptr;
        m_ok &= value.GetKind() == Json::Kind::String;
        const std::string& text = value.Text();
        auto* const copy = static_cast<char*>(physics::Allocate(text.size() + 1));
        std::memcpy(copy, text.c_str(), text.size() + 1);
        m_owner->texts.push_back(copy);
        return copy;
    }

    // The object a value refers to, which has to be a T made already; null for null.
    template <typename T>
    T* Object(const Json& value)
    {
        if (value.IsNull())
            return nullptr;
        const uint64_t index = Whole(value, UINT32_MAX);
        T* const object =
            m_ok && index < m_made.size() ? dynamic_cast<T*>(m_made[static_cast<std::size_t>(index)]) : nullptr;
        m_ok &= object != nullptr;
        return object;
    }
    template <typename T>
    T* Object(const Json& object, std::string_view name)
    {
        return Object<T>(Member(object, name));
    }

    // None of a list's may be null.
    template <typename T>
    std::vector<T*> Objects(const Json& object, std::string_view name)
    {
        std::vector<T*> out;
        const Json& list = Items(object, name);
        for (std::size_t i = 0; m_ok && i < list.Count(); ++i)
        {
            out.push_back(Object<T>(list.At(i)));
            m_ok &= out.back() != nullptr;
        }
        return out;
    }

    void Motors(const Json& object, ConstraintMotor* (&out)[3])
    {
        const Json& list = Items(object, "motors");
        m_ok &= list.Count() == std::size(out);
        for (std::size_t i = 0; m_ok && i < std::size(out); ++i)
            out[i] = Object<ConstraintMotor>(list.At(i));
    }

    // All an object points to has to be made before it.
    template <typename T, typename... Args>
    T* New(Args&&... args)
    {
        T* const object = new T(std::forward<Args>(args)...);
        object->memSizeAndFlags = 0;
        m_owner->objects.push_back(object);
        return object;
    }

    // ---- Shapes

    float Radius(const Json& from) { return Float(from, "radius"); } // a convex shape's

    HavokReferencedObject* Sphere(const Json& from) { return New<physics::SphereShape>(Radius(from)); }

    HavokReferencedObject* Cylinder(const Json& from)
    {
        return New<physics::CylinderShape>(Vector(Member(from, "start"), 0.0f), Vector(Member(from, "end"), 0.0f),
                                           Float(from, "cylinderRadius"), Radius(from));
    }

    HavokReferencedObject* Box(const Json& from)
    {
        return New<physics::BoxShape>(Vector(Member(from, "halfExtents"), 0.0f), Radius(from));
    }

    HavokReferencedObject* ConvexHull(const Json& from)
    {
        auto* const shape = New<physics::ConvexVerticesShape>(Radius(from));
        const Json& vertices = Items(from, "vertices");
        shape->vertices.reserve(vertices.Count());
        for (std::size_t i = 0; m_ok && i < vertices.Count(); ++i)
            shape->vertices.push_back(Vector(vertices.At(i), 0.0f));
        const Json& planes = Items(from, "planes");
        shape->planes.reserve(planes.Count());
        for (std::size_t i = 0; m_ok && i < planes.Count(); ++i)
            shape->planes.push_back(Vector(planes.At(i)));

        const Json& faces = Member(from, "faces");
        if (faces.IsNull())
            return shape;
        m_ok &= faces.GetKind() == Json::Kind::Array;
        shape->hasConnectivity = true;
        for (std::size_t i = 0; m_ok && i < faces.Count(); ++i)
        {
            const Json& face = faces.At(i);
            m_ok &= face.GetKind() == Json::Kind::Array && face.Count() <= UINT8_MAX;
            shape->faceVertexCounts.push_back(static_cast<uint8_t>(face.Count()));
            for (std::size_t j = 0; m_ok && j < face.Count(); ++j)
            {
                const uint64_t vertex = Whole(face.At(j), UINT16_MAX);
                m_ok &= vertex < shape->vertices.size();
                shape->faceVertices.push_back(static_cast<uint16_t>(vertex));
            }
        }
        return shape;
    }

    HavokReferencedObject* Translated(const Json& from)
    {
        const auto* const child = Object<HavokShape>(from, "shape");
        const Vec4 translation = Vector(Member(from, "translation"), 0.0f);
        return child ? New<physics::ConvexTranslateShape>(child, translation) : nullptr;
    }

    HavokReferencedObject* Transformed(const Json& from)
    {
        const auto* const child = Object<HavokShape>(from, "shape");
        const Matrix44 transform = Frame(from, "transform");
        return child ? New<physics::ConvexTransformShape>(child, transform) : nullptr;
    }

    HavokReferencedObject* List(const Json& from)
    {
        const Json& children = Items(from, "children");
        std::vector<HavokReferencedObject*> shapes;
        for (std::size_t i = 0; m_ok && i < children.Count(); ++i)
        {
            shapes.push_back(Object<HavokShape>(children.At(i), "shape"));
            m_ok &= shapes.back() != nullptr;
        }
        if (!m_ok)
            return nullptr;
        auto* const list = New<HavokListShape>(shapes.data(), static_cast<int32_t>(shapes.size()));
        for (std::size_t i = 0; i < list->children.size(); ++i)
        {
            list->children[i].filterInfo = Unsigned(children.At(i), "filterInfo");
            list->children[i].enabled = Flag(children.At(i), "enabled");
        }
        return list;
    }

    // Its triangles and all parts' materials are the asset's, whose loader points them at it.
    HavokReferencedObject* Mesh(const Json& from)
    {
        auto* const mesh =
            New<physics::ExtendedMeshShape>(Radius(from), static_cast<int32_t>(Unsigned(from, "keyBits", 31)));
        mesh->scaling = Vector(Member(from, "scaling"), 0.0f);
        const Json& shapeParts = Items(from, "shapeParts");
        for (std::size_t i = 0; m_ok && i < shapeParts.Count(); ++i)
        {
            const Json& fromPart = shapeParts.At(i);
            physics::ExtendedMeshShape::ShapesSubpart part;
            part.materials.type = 1;
            part.materials.materialIndexKind = 1;
            part.materials.materialCount = 1;
            for (const HavokShape* const shape : Objects<HavokShape>(fromPart, "shapes"))
                part.shapes.push_back(shape);
            const Json& translation = Member(fromPart, "translation");
            const Json& rotation = Member(fromPart, "rotation");
            part.hasTranslation = !translation.IsNull();
            part.hasRotation = !rotation.IsNull();
            if (part.hasTranslation)
                part.translation = Vector(translation, 0.0f);
            if (part.hasRotation)
                part.rotation = Vector(rotation);
            mesh->shapes.push_back(std::move(part));
        }

        const Json& triangles = Member(from, "triangles");
        if (!triangles.IsNull())
        {
            HavokTrianglesSubpart part{};
            part.materialIndexKind = 1;
            part.triangleCount = static_cast<int32_t>(Unsigned(triangles, "count", INT32_MAX));
            part.vertexStride = sizeof(float) * 3;
            part.vertexCount = static_cast<int32_t>(Unsigned(triangles, "vertices", INT32_MAX));
            part.indexStride = sizeof(uint16_t) * 3;
            part.indexKind = 1;
            mesh->AddTriangles(part);
        }
        return mesh;
    }

    HavokReferencedObject* MeshTree(const Json& from)
    {
        const auto* const collection = Object<HavokShape>(from, "shape");
        return collection ? New<physics::MoppTreeShape>(collection) : nullptr;
    }

    // ---- Bodies and constraints

    HavokReferencedObject* Body(const Json& from)
    {
        const Vec4 inverseInertia = Vector(Member(from, "inverseInertia"), 0.0f);
        const float inverseMass = Float(from, "inverseMass");
        HavokRigidBodyCinfo info;
        hkpRigidBodyCinfo_ctor(&info);
        info.collisionFilterInfo = Unsigned(from, "filterInfo");
        info.shape = Object<HavokShape>(from, "shape");
        info.responseType[0] = static_cast<uint8_t>(Unsigned(from, "responseType", UINT8_MAX));
        info.contactCallbackDelay = static_cast<uint16_t>(Unsigned(from, "contactCallbackDelay", UINT16_MAX));
        info.position = Vector(Member(from, "position"), 1.0f);
        info.rotation = Vector(Member(from, "rotation"));
        info.linearVelocity = Vector(Member(from, "linearVelocity"), 0.0f);
        info.angularVelocity = Vector(Member(from, "angularVelocity"), 0.0f);
        info.inertiaTensor[0] = Vec4{Inverse(inverseInertia.x), 0.0f, 0.0f, 0.0f};
        info.inertiaTensor[1] = Vec4{0.0f, Inverse(inverseInertia.y), 0.0f, 0.0f};
        info.inertiaTensor[2] = Vec4{0.0f, 0.0f, Inverse(inverseInertia.z), 0.0f};
        info.centerOfMass = Vector(Member(from, "centerOfMass"), 0.0f);
        info.mass = Inverse(inverseMass);
        info.materialAndLimits[0] = Float(from, "linearDamping");
        info.materialAndLimits[1] = Float(from, "angularDamping");
        info.materialAndLimits[2] = Float(from, "friction");
        info.materialAndLimits[3] = Float(from, "restitution");
        info.materialAndLimits[4] = Float(from, "maxLinearVelocity");
        info.materialAndLimits[5] = Float(from, "maxAngularVelocity");
        info.materialAndLimits[6] = Float(from, "allowedPenetration");
        info.motionType = static_cast<int8_t>(Unsigned(from, "motionType", INT8_MAX));
        info.quality = static_cast<int8_t>(Unsigned(from, "quality", INT8_MAX));
        if (!m_ok)
            return nullptr;

        auto* const body = New<RigidBody>(info);
        // As the text has them, not through the inverse twice.
        body->motion.inverseMass = inverseMass;
        body->motion.inverseInertia.x = inverseInertia.x;
        body->motion.inverseInertia.y = inverseInertia.y;
        body->motion.inverseInertia.z = inverseInertia.z;
        body->objectRadius = Float(from, "objectRadius");
        body->name = Text(from, "name");
        const Json& properties = Items(from, "properties");
        for (std::size_t i = 0; m_ok && i < properties.Count(); ++i)
        {
            const Json& property = properties.At(i);
            body->properties.push_back(
                physics::Property{Unsigned(property, "key"), Whole(Member(property, "value"), UINT64_MAX)});
        }
        return body;
    }

    HavokReferencedObject* Constraint(const Json& from)
    {
        auto* const data = Object<physics::ConstraintData>(from, "data");
        const Json& bodies = Items(from, "bodies");
        m_ok &= bodies.Count() == 2;
        if (!data || !m_ok)
            return nullptr;
        auto* const bodyA = Object<RigidBody>(bodies.At(0));
        auto* const bodyB = Object<RigidBody>(bodies.At(1));
        auto* const constraint = New<physics::ConstraintInstance>(
            bodyA, bodyB, data, static_cast<uint8_t>(Unsigned(from, "priority", UINT8_MAX)));
        constraint->wantsRuntime = Flag(from, "wantRuntime");
        constraint->name = Text(from, "name");
        return constraint;
    }

    HavokReferencedObject* BallSocket(const Json& from)
    {
        auto* const data = New<physics::BallSocketData>();
        data->pivotA = Vector(Member(from, "pivotA"), 0.0f);
        data->pivotB = Vector(Member(from, "pivotB"), 0.0f);
        return data;
    }

    template <typename T>
    T* Framed(const Json& from)
    {
        auto* const data = New<T>();
        data->frameA = Frame(from, "frameA");
        data->frameB = Frame(from, "frameB");
        return data;
    }

    void Limit(const Json& object, std::string_view name, physics::AxisLimit* out, bool hasTau = true)
    {
        const Json& from = Member(object, name);
        out->enabled = Flag(from, "enabled");
        out->min = Float(from, "min");
        out->max = Float(from, "max");
        if (hasTau)
            out->tau = Float(from, "tau");
    }

    void Angles(const Json& from, physics::RagdollAngles* out)
    {
        Limit(from, "twist", &out->twist);
        Limit(from, "cone", &out->cone);
        Limit(from, "planes", &out->planes);
    }

    HavokReferencedObject* Hinge(const Json& from) { return Framed<physics::HingeData>(from); }

    HavokReferencedObject* LimitedHinge(const Json& from)
    {
        auto* const data = Framed<physics::LimitedHingeData>(from);
        data->motorEnabled = Flag(from, "motorEnabled");
        data->targetAngle = Float(from, "targetAngle");
        data->motor = Object<ConstraintMotor>(from, "motor");
        data->frictionEnabled = Flag(from, "frictionEnabled");
        data->maxFrictionTorque = Float(from, "maxFrictionTorque");
        Limit(from, "limit", &data->limit);
        return data;
    }

    HavokReferencedObject* Prismatic(const Json& from)
    {
        auto* const data = Framed<physics::PrismaticData>(from);
        data->motorEnabled = Flag(from, "motorEnabled");
        data->targetPosition = Float(from, "targetPosition");
        data->motor = Object<ConstraintMotor>(from, "motor");
        data->frictionEnabled = Flag(from, "frictionEnabled");
        data->maxFrictionForce = Float(from, "maxFrictionForce");
        Limit(from, "limit", &data->limit, false);
        return data;
    }

    HavokReferencedObject* Ragdoll(const Json& from)
    {
        auto* const data = Framed<physics::RagdollData>(from);
        data->motorsEnabled = Flag(from, "motorsEnabled");
        const Matrix44 target = Frame(from, "target", 3);
        std::copy_n(target.r, std::size(data->target), data->target);
        Motors(from, data->motors);
        data->frictionEnabled = Flag(from, "frictionEnabled");
        data->maxFrictionTorque = Float(from, "maxFrictionTorque");
        Angles(from, &data->angles);
        return data;
    }

    HavokReferencedObject* RagdollLimits(const Json& from)
    {
        auto* const data = New<physics::RagdollLimitsData>();
        data->frameA = Frame(from, "rotationA", 3);
        data->frameB = Frame(from, "rotationB", 3);
        Angles(from, &data->angles);
        return data;
    }

    template <typename T>
    T* Motor(const Json& from)
    {
        auto* const motor = New<T>();
        motor->minForce = Float(from, "minForce");
        motor->maxForce = Float(from, "maxForce");
        return motor;
    }

    HavokReferencedObject* PositionMotor(const Json& from)
    {
        auto* const motor = Motor<physics::PositionMotor>(from);
        motor->tau = Float(from, "tau");
        motor->damping = Float(from, "damping");
        motor->proportionalRecoveryVelocity = Float(from, "proportionalRecoveryVelocity");
        motor->constantRecoveryVelocity = Float(from, "constantRecoveryVelocity");
        return motor;
    }

    HavokReferencedObject* VelocityMotor(const Json& from)
    {
        auto* const motor = Motor<physics::VelocityMotor>(from);
        motor->tau = Float(from, "tau");
        motor->velocityTarget = Float(from, "velocityTarget");
        motor->useVelocityTargetFromConstraintTargets = Flag(from, "useVelocityTargetFromConstraintTargets");
        return motor;
    }

    HavokReferencedObject* SpringDamperMotor(const Json& from)
    {
        auto* const motor = Motor<physics::SpringDamperMotor>(from);
        motor->springConstant = Float(from, "springConstant");
        motor->springDamping = Float(from, "springDamping");
        return motor;
    }

    // ---- Chains

    HavokReferencedObject* PoweredChainData(const Json& from)
    {
        std::vector<HavokPoweredLink> links;
        const Json& list = Items(from, "links");
        for (std::size_t i = 0; m_ok && i < list.Count(); ++i)
        {
            const Json& fromLink = list.At(i);
            HavokPoweredLink& link = links.emplace_back();
            link.pivotA = Vector(Member(fromLink, "pivotA"), 0.0f);
            link.pivotB = Vector(Member(fromLink, "pivotB"), 0.0f);
            link.targetA = Vector(Member(fromLink, "targetA"));
            link.targetB = Vector(Member(fromLink, "targetB"));
            ConstraintMotor* motors[3] = {};
            Motors(fromLink, motors);
            std::copy(std::begin(motors), std::end(motors), link.motors);
            link.switchesTarget = Flag(fromLink, "switchBodies");
        }
        auto* const data = New<physics::PoweredChainData>();
        data->tau = Float(from, "tau");
        data->damping = Float(from, "damping");
        data->cfmLinAdd = Float(from, "cfmLinAdd");
        data->cfmLinMul = Float(from, "cfmLinMul");
        data->cfmAngAdd = Float(from, "cfmAngAdd");
        data->cfmAngMul = Float(from, "cfmAngMul");
        data->maxErrorDistance = Float(from, "maxErrorDistance");
        Fill(&data->links, links);
        return data;
    }

    HavokReferencedObject* Chain(const Json& from)
    {
        auto* const data = Object<physics::PoweredChainData>(from, "data");
        const std::vector<RigidBody*> bodies = Objects<RigidBody>(from, "bodies");
        if (!data || !m_ok)
            return nullptr;
        auto* const chain = New<OwnedChain>(data);
        for (RigidBody* const body : bodies)
            hkpConstraintChainInstance_addEntity(chain, body);
        return chain;
    }

    HavokReferencedObject* PoweredChainMapper(const Json& from)
    {
        using Mapper = physics::PoweredChainMapper;
        const Json& targetList = Items(from, "targets");
        std::vector<Mapper::Target> targets;
        for (std::size_t i = 0; m_ok && i < targetList.Count(); ++i)
        {
            Mapper::Target& target = targets.emplace_back();
            target.chainData = Object<physics::PoweredChainData>(targetList.At(i), "chainData");
            target.infoIndex = static_cast<int32_t>(Unsigned(targetList.At(i), "link", INT32_MAX));
            m_ok &= target.chainData && target.infoIndex < target.chainData->links.size;
        }
        const Json& linkList = Items(from, "links");
        std::vector<Mapper::Link> links;
        for (std::size_t i = 0; m_ok && i < linkList.Count(); ++i)
        {
            Mapper::Link& link = links.emplace_back();
            link.firstTarget = static_cast<int32_t>(Unsigned(linkList.At(i), "firstTarget", INT32_MAX));
            link.numTargets = static_cast<int32_t>(Unsigned(linkList.At(i), "targetCount", INT32_MAX));
            link.limitConstraint = Object<physics::ConstraintInstance>(linkList.At(i), "limits");
            m_ok &= int64_t{link.firstTarget} + link.numTargets <= static_cast<int64_t>(targets.size());
        }
        std::vector<HavokConstraintChainInstance*> chains = Objects<HavokConstraintChainInstance>(from, "chains");
        auto* const mapper = New<Mapper>();
        Fill(&mapper->links, links);
        Fill(&mapper->targets, targets);
        Fill(&mapper->chains, chains);
        return mapper;
    }

    // ---- What holds the rest

    HavokReferencedObject* System(const Json& from)
    {
        // The arrays hold void*, which has to come from this base.
        const auto bodies = Objects<RigidBody>(from, "bodies");
        // Mr Patch's ragdolls list their chains here too, after the pairs.
        const auto constraints = Objects<HavokReferencedObject>(from, "constraints");
        for (const HavokReferencedObject* const constraint : constraints)
            m_ok &= dynamic_cast<const physics::ConstraintInstance*>(constraint) ||
                    dynamic_cast<const HavokConstraintChainInstance*>(constraint);
        auto* const system = New<OwnedSystem>();
        Fill(&system->bodies, std::vector<HavokReferencedObject*>(bodies.begin(), bodies.end()));
        Fill(&system->constraints, constraints);
        system->name = Text(from, "name");
        system->isActive = Flag(from, "active");
        return system;
    }

    HavokReferencedObject* Data(const Json& from)
    {
        const auto systems = Objects<HavokPhysicsSystemBase>(from, "systems");
        auto* const data = New<PhysicsData>();
        data->systems.assign(systems.begin(), systems.end());
        return data;
    }

    HavokReferencedObject* Container(const Json& from)
    {
        const Json& list = Items(from, "variants");
        auto* const container = New<RootContainer>();
        for (std::size_t i = 0; m_ok && i < list.Count(); ++i)
        {
            const char* const name = Text(list.At(i), "class");
            container->variants.push_back({name, Object<HavokReferencedObject>(list.At(i), "object")});
        }
        return container;
    }

    Owner* m_owner;
    std::vector<HavokReferencedObject*> m_made; // by their place in the list
    bool m_ok = true;
};

std::mutex g_classMutex;
std::unordered_map<const void*, const HavokClass*> g_classes; // by vtable

const void* VtableOf(const void* object)
{
    return *static_cast<const void* const*>(object);
}
} // namespace

physics::BuiltObjects physics::BuildObjects(const void* text, uint32_t size, std::string_view type)
{
    Json objects;
    std::string why;
    if (!Json::Parse({static_cast<const char*>(text), size}, &objects, &why))
        return {};
    auto* const owner = new Owner;
    HavokReferencedObject* const contents = Builder(owner).Run(objects, type);
    if (!contents)
    {
        delete owner;
        return {};
    }
    return {owner, contents};
}

HavokTrianglesSubpart* physics::FirstTriangles(void* contents)
{
    auto* const mesh = const_cast<ExtendedMeshShape*>(MeshOf(AsShape(contents)));
    return mesh && !mesh->triangles.empty() ? &mesh->triangles[0] : nullptr;
}

void physics::PrepareShape(const void* shape)
{
    if (shape)
        AsShape(shape)->Jolt();
}

// 0x8291DD28
const char* hkClass_getName(const HavokClass* cls)
{
    return cls->name;
}

// 0x829F5020
void* hkRootLevelContainer_FindObjectByType(void* container, const char* className, const void* previous)
{
    const auto& variants =
        static_cast<const RootContainer*>(static_cast<HavokReferencedObject*>(container))->variants;
    auto it = variants.begin();
    if (previous)
    {
        it = std::find_if(it, variants.end(), [previous](const auto& variant) { return variant.object == previous; });
        if (it != variants.end())
            ++it;
    }
    it = std::find_if(it, variants.end(), [className](const auto& variant) {
        return variant.className && std::strcmp(variant.className, className) == 0;
    });
    return it == variants.end() ? nullptr : it->object;
}

HavokReferencedObject** HavokPhysicsData_Systems(const void* data, int32_t* count)
{
    const auto* const own = static_cast<const PhysicsData*>(static_cast<const HavokReferencedObject*>(data));
    *count = static_cast<int32_t>(own->systems.size());
    return const_cast<HavokReferencedObject**>(own->systems.data());
}

void HavokRegisterVtable(const void* object, HavokClass* cls)
{
    const std::lock_guard<std::mutex> lock(g_classMutex);
    g_classes[VtableOf(object)] = cls;
}

const HavokClass* HavokObject_Class(const void* object)
{
    if (const auto* const shape = dynamic_cast<const HavokShape*>(static_cast<const HavokReferencedObject*>(object)))
    {
        switch (shape->type)
        {
        case kShapeConvexVertices:
            return &g_convexVerticesShapeClass;
        case kShapeList:
            return &g_listShapeClass;
        case kShapeMoppTree:
            return &g_moppTreeShapeClass;
        case kShapeExtendedMesh:
            return &g_extendedMeshShapeClass;
        default:
            break;
        }
    }
    if (!object)
        return nullptr;
    const std::lock_guard<std::mutex> lock(g_classMutex);
    const auto it = g_classes.find(VtableOf(object));
    return it == g_classes.end() ? nullptr : it->second;
}
