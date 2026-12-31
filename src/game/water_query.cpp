#include "game/water_query.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/memory.h"
#include "core/vector_constants.h"
#include "game/entity_math.h"
#include "game/worlds.h"
#include "libraries/havok.h"

int32_t g_probeDragEnabled = 1;        // 0x82D9A0C8
int32_t g_probeLiftEnabled = 1;        // 0x82D9A0CC
int32_t g_probeBuoyancyEnabled = 1;    // 0x82D9A0D0
int32_t g_probeDragForced = 0;         // 0x82D9A0D4
int32_t g_probeLiftForced = 0;         // 0x82D9A0D8
int32_t g_probeBuoyancyForced = 0;     // 0x82D9A0DC
int32_t g_probeListenersEnabled = 1;   // 0x82D9A0E4
int32_t g_probeSpinDampingEnabled = 1; // 0x82D9A0EC
float g_probeDragScale = 0.5f;         // 0x82D9A0F0
float g_airDensity = 1.3f;             // 0x82D9A0F8
float g_airDensityFalloff = 0.002f;    // 0x82D9A0FC
float g_waterDensity = 60.0f;          // 0x82D9A100

namespace
{
constexpr float kNoWater = -1000000.0f; // flt_82109984

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec4 Scale(const Vec4& a, float s)
{
    return Vec4{a.x * s, a.y * s, a.z * s, a.w * s};
}

Vec4 Mul(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w};
}

// a times s, plus b.
Vec4 MulAdd(const Vec4& a, float s, const Vec4& b)
{
    return Vec4{a.x * s + b.x, a.y * s + b.y, a.z * s + b.z, a.w * s + b.w};
}

Vec4 Cross(const Vec4& a, const Vec4& b)
{
    return Vec4{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 0.0f};
}

Vec4 Min(const Vec4& a, const Vec4& b)
{
    return Vec4{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z), std::min(a.w, b.w)};
}

Vec4 Max(const Vec4& a, const Vec4& b)
{
    return Vec4{std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z), std::max(a.w, b.w)};
}

float Length3(const Vec4& a)
{
    return std::sqrt(Dot3(a, a));
}

void ClearList(InlineArray* list)
{
    list->count = 0;
    list->end = list->data;
}

constexpr ProbeShapeFace Face(int32_t count, uint8_t a, uint8_t b, uint8_t c, uint8_t d, float area, Vec4 normal)
{
    return ProbeShapeFace{count, {a, b, c, d}, area, normal};
}

constexpr ProbeShapeSphere Point(Vec4 point, float radius, float volumeFraction)
{
    return ProbeShapeSphere{point, radius, volumeFraction, {}};
}

constexpr Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kPlusX{1.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kMinusX{-1.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kPlusY{0.0f, 1.0f, 0.0f, 0.0f};
constexpr Vec4 kMinusY{0.0f, -1.0f, 0.0f, 0.0f};
constexpr Vec4 kPlusZ{0.0f, 0.0f, 1.0f, 0.0f};
constexpr Vec4 kMinusZ{0.0f, 0.0f, -1.0f, 0.0f};

// Shapes 0 and 4 to 10: a box from low to high, its four side faces then its top and bottom.
constexpr ProbeShape Box(Vec4 low, Vec4 high, float scale, float side, float ends, int32_t count,
                             ProbeShapeSphere p0, ProbeShapeSphere p1, ProbeShapeSphere p2,
                             ProbeShapeSphere p3, ProbeShapeSphere p4)
{
    ProbeShape shape{};
    shape.pointCount = 8;
    shape.faceCount = 6;
    shape.sphereCount = count;
    shape.volume = scale;
    shape.points[0] = Vec4{low.x, high.y, high.z, 0.0f};
    shape.points[1] = Vec4{high.x, high.y, high.z, 0.0f};
    shape.points[2] = Vec4{low.x, low.y, high.z, 0.0f};
    shape.points[3] = Vec4{high.x, low.y, high.z, 0.0f};
    shape.points[4] = Vec4{low.x, high.y, low.z, 0.0f};
    shape.points[5] = Vec4{high.x, high.y, low.z, 0.0f};
    shape.points[6] = Vec4{low.x, low.y, low.z, 0.0f};
    shape.points[7] = Vec4{high.x, low.y, low.z, 0.0f};
    shape.faces[0] = Face(4, 0, 1, 3, 2, side, kPlusZ);
    shape.faces[1] = Face(4, 4, 0, 2, 6, side, kMinusX);
    shape.faces[2] = Face(4, 5, 4, 6, 7, side, kMinusZ);
    shape.faces[3] = Face(4, 1, 5, 7, 3, side, kPlusX);
    shape.faces[4] = Face(4, 4, 5, 1, 0, ends, kPlusY);
    shape.faces[5] = Face(4, 2, 3, 7, 6, ends, kMinusY);
    shape.spheres[0] = p0;
    shape.spheres[1] = p1;
    shape.spheres[2] = p2;
    shape.spheres[3] = p3;
    shape.spheres[4] = p4;
    return shape;
}

constexpr ProbeShape Box(float x, float y, float z, float scale, float side, float ends, int32_t count,
                             ProbeShapeSphere p0, ProbeShapeSphere p1, ProbeShapeSphere p2,
                             ProbeShapeSphere p3, ProbeShapeSphere p4)
{
    return Box(Vec4{-x, -y, -z, 0.0f}, Vec4{x, y, z, 0.0f}, scale, side, ends, count, p0, p1, p2, p3, p4);
}

constexpr ProbeShapeSphere kNoPoint = Point(kZero, 0.0f, 0.0f);

// Shape 1: half the unit box, cut through two of its edges.
constexpr ProbeShape Wedge()
{
    ProbeShape shape{};
    shape.pointCount = 6;
    shape.faceCount = 5;
    shape.sphereCount = 5;
    shape.volume = 0.5f;
    shape.points[0] = Vec4{-0.5f, -0.5f, 0.5f, 0.0f};
    shape.points[1] = Vec4{0.5f, -0.5f, 0.5f, 0.0f};
    shape.points[2] = Vec4{-0.5f, 0.5f, -0.5f, 0.0f};
    shape.points[3] = Vec4{0.5f, 0.5f, -0.5f, 0.0f};
    shape.points[4] = Vec4{-0.5f, -0.5f, -0.5f, 0.0f};
    shape.points[5] = Vec4{0.5f, -0.5f, -0.5f, 0.0f};
    shape.faces[0] = Face(4, 2, 3, 1, 0, 1.42f, Vec4{0.0f, 0.7071f, 0.7071f, 0.0f});
    shape.faces[1] = Face(4, 0, 1, 5, 4, 1.0f, kMinusY);
    shape.faces[2] = Face(4, 4, 5, 3, 2, 1.0f, kMinusZ);
    shape.faces[3] = Face(3, 2, 0, 4, 0, 0.5f, kMinusX);
    shape.faces[4] = Face(3, 3, 5, 1, 0, 0.5f, kPlusX);
    shape.spheres[0] = Point(kZero, 0.6204f, 1.0f);
    shape.spheres[1] = Point(Vec4{-0.25f, -0.25f, -0.25f, 0.0f}, 0.3102f, 0.25f);
    shape.spheres[2] = Point(Vec4{0.25f, -0.25f, -0.25f, 0.0f}, 0.3102f, 0.25f);
    shape.spheres[3] = Point(Vec4{0.0f, 0.25f, -0.25f, 0.0f}, 0.3102f, 0.25f);
    shape.spheres[4] = Point(Vec4{0.0f, -0.25f, 0.25f, 0.0f}, 0.3102f, 0.25f);
    return shape;
}

// Shape 2: a corner of the unit box.
constexpr ProbeShape Corner()
{
    ProbeShape shape{};
    shape.pointCount = 4;
    shape.faceCount = 4;
    shape.sphereCount = 1;
    shape.volume = 0.1667f;
    shape.points[0] = Vec4{-0.5f, -0.5f, 0.5f, 0.0f};
    shape.points[1] = Vec4{-0.5f, 0.5f, -0.5f, 0.0f};
    shape.points[2] = Vec4{-0.5f, -0.5f, -0.5f, 0.0f};
    shape.points[3] = Vec4{0.5f, -0.5f, -0.5f, 0.0f};
    shape.faces[0] = Face(3, 1, 3, 0, 0, 0.87f, Vec4{0.5774f, 0.5774f, 0.5774f, 0.0f});
    shape.faces[1] = Face(3, 1, 0, 2, 0, 0.5f, kMinusX);
    shape.faces[2] = Face(3, 1, 2, 3, 0, 0.5f, kMinusZ);
    shape.faces[3] = Face(3, 0, 3, 2, 0, 0.5f, kMinusY);
    shape.spheres[0] = Point(Vec4{-0.33f, -0.33f, -0.33f, 0.0f}, 0.3414f, 1.0f);
    return shape;
}

// Shape 3: a pyramid on the unit box's bottom face.
constexpr ProbeShape Pyramid()
{
    ProbeShape shape{};
    shape.pointCount = 5;
    shape.faceCount = 5;
    shape.sphereCount = 5;
    shape.volume = 0.3334f;
    shape.points[0] = Vec4{0.0f, 0.5f, 0.0f, 0.0f};
    shape.points[1] = Vec4{-0.5f, -0.5f, 0.5f, 0.0f};
    shape.points[2] = Vec4{0.5f, -0.5f, 0.5f, 0.0f};
    shape.points[3] = Vec4{-0.5f, -0.5f, -0.5f, 0.0f};
    shape.points[4] = Vec4{0.5f, -0.5f, -0.5f, 0.0f};
    shape.faces[0] = Face(3, 0, 2, 1, 0, 0.63f, Vec4{0.0f, 0.4472f, 0.8944f, 0.0f});
    shape.faces[1] = Face(3, 0, 1, 3, 0, 0.63f, Vec4{-0.8944f, 0.4472f, 0.0f, 0.0f});
    shape.faces[2] = Face(3, 0, 3, 4, 0, 0.63f, Vec4{0.0f, 0.4472f, -0.8944f, 0.0f});
    shape.faces[3] = Face(3, 0, 4, 2, 0, 0.63f, Vec4{0.8944f, 0.4472f, 0.0f, 0.0f});
    shape.faces[4] = Face(4, 1, 2, 4, 3, 1.0f, kMinusY);
    shape.spheres[0] = Point(Vec4{0.0f, -0.1f, 0.0f, 0.0f}, 0.6204f, 1.0f);
    shape.spheres[1] = Point(Vec4{0.0f, 0.23f, 0.0f, 0.0f}, 0.271f, 0.25f);
    shape.spheres[2] = Point(Vec4{0.0f, -0.23f, -0.23f, 0.0f}, 0.271f, 0.25f);
    shape.spheres[3] = Point(Vec4{-0.23f, -0.23f, 0.23f, 0.0f}, 0.271f, 0.25f);
    shape.spheres[4] = Point(Vec4{0.23f, -0.23f, 0.23f, 0.0f}, 0.271f, 0.25f);
    return shape;
}

// The directions LinkFaces sums faces for, 0x82DA28A4.
constexpr int32_t kDirections[6] = {1, 2, 4, 8, 16, 32};
} // namespace

const ProbeShape kProbeShapes[11] = { // 0x82D9F9A0
    // 0x82CEDC68
    Box(0.5f, 0.5f, 0.5f, 1.0f, 1.0f, 1.0f, 1, Point(kZero, 0.6204f, 1.0f), kNoPoint, kNoPoint, kNoPoint, kNoPoint),
    // 0x82CEDE48
    Wedge(),
    // 0x82CEE038
    Corner(),
    // 0x82CEE1F0
    Pyramid(),
    // 0x82CEE3E0
    Box(0.41f, 0.5f, 0.41f, 0.6666f, 0.82f, 0.67f, 3, Point(kZero, 0.5419f, 1.0f),
        Point(Vec4{0.0f, 0.11f, 0.0f, 0.0f}, 0.4301f, 0.5f), Point(Vec4{0.0f, -0.11f, 0.0f, 0.0f}, 0.4301f, 0.5f),
        kNoPoint, kNoPoint),
    // 0x82CEE5D8
    Box(0.29f, 0.5f, 0.29f, 0.3333f, 0.58f, 0.33f, 1, Point(kZero, 0.4301f, 1.0f), kNoPoint, kNoPoint, kNoPoint,
        kNoPoint),
    // 0x82CEE7B8
    Box(0.5f, 0.33f, 0.5f, 0.6666f, 0.67f, 1.0f, 5, Point(kZero, 0.6204f, 1.0f),
        Point(Vec4{-0.21f, 0.0f, 0.21f, 0.0f}, 0.3414f, 0.25f), Point(Vec4{0.21f, 0.0f, 0.21f, 0.0f}, 0.3414f, 0.25f),
        Point(Vec4{-0.21f, 0.0f, -0.21f, 0.0f}, 0.3414f, 0.25f),
        Point(Vec4{0.21f, 0.0f, -0.21f, 0.0f}, 0.3414f, 0.25f)),
    // 0x82CEE9C0
    Box(0.5f, 0.17f, 0.5f, 0.3333f, 0.33f, 1.0f, 5, Point(kZero, 0.6204f, 1.0f),
        Point(Vec4{-0.25f, 0.0f, 0.25f, 0.0f}, 0.271f, 0.25f), Point(Vec4{0.25f, 0.0f, 0.25f, 0.0f}, 0.271f, 0.25f),
        Point(Vec4{-0.25f, 0.0f, -0.25f, 0.0f}, 0.271f, 0.25f),
        Point(Vec4{0.25f, 0.0f, -0.25f, 0.0f}, 0.271f, 0.25f)),
    // 0x82CEEBC8
    Box(Vec4{0.0f, -0.5f, 0.0f, 0.0f}, Vec4{0.5f, 0.5f, 0.5f, 0.0f}, 0.25f, 0.5f, 0.25f, 3,
        Point(Vec4{0.25f, 0.0f, 0.25f, 0.0f}, 0.6204f, 1.0f), Point(Vec4{0.25f, 0.25f, 0.25f, 0.0f}, 0.3102f, 0.5f),
        Point(Vec4{0.25f, -0.25f, 0.25f, 0.0f}, 0.3102f, 0.5f), kNoPoint, kNoPoint),
    // 0x82CEEDC8
    Box(Vec4{-0.1f, -0.5f, -0.1f, 0.0f}, Vec4{0.5f, 0.5f, 0.5f, 0.0f}, 0.36f, 0.6f, 0.36f, 3,
        Point(Vec4{0.2f, 0.0f, 0.2f, 0.0f}, 0.5831f, 1.0f), Point(Vec4{0.2f, 0.25f, 0.2f, 0.0f}, 0.3503f, 0.5f),
        Point(Vec4{0.2f, -0.25f, 0.2f, 0.0f}, 0.3503f, 0.5f), kNoPoint, kNoPoint),
    // 0x82CEEFC8
    Box(1.0f, 1.0f, 1.0f, 4.1888f, 1.0f, 1.0f, 1, Point(kZero, 1.0f, 1.0f), kNoPoint, kNoPoint, kNoPoint, kNoPoint),
};

// 0x8234E620
const ProbeShape* ProbeShape_Get(uint32_t kind)
{
    return kind >= 1 && kind <= 10 ? &kProbeShapes[kind] : &kProbeShapes[0];
}

// 0x8234E6D0
int32_t ProbeShape_GetFaceCount(uint32_t kind)
{
    return ProbeShape_Get(kind)->faceCount;
}

// 0x8234E788
float ProbeShape_GetVolume(uint32_t kind)
{
    return ProbeShape_Get(kind)->volume;
}

// 0x8234AE60
RigidBodyProbe::RigidBodyProbe()
{
    ownerWorld = nullptr;
    gridMin = Vec4{-0.5f, -0.5f, -0.5f, 0.0f};
    gridMax = Vec4{0.5f, 0.5f, 0.5f, 0.0f};
    waterFlags = 0;
    usesFirstSphereOnly = 0;
    unk4C = 0;
    ignoresWaterPush = 0;
    isEnabled = 1;
    airCallback = RigidBodyProbe_DefaultGetAir;
    waterCallback = RigidBodyProbe_DefaultGetWaterHeight;
    airDensity = g_airDensity;
    waterDensity = g_waterDensity;
    listenerCount = 0;
    totalVolume = 0.0f;
    nextGroup = 1;
    groupMask = 1;
    underwaterVolume = 0.0f;
    weightedUnderwaterVolume = 0.0f;
    unk100 = 0.0f;
    unk104 = 0.0f;
    unk70 = kZero;
    unk110 = kZero; // v77
    std::fill(std::begin(openFaceAreas), std::end(openFaceAreas), 0.0f);
    std::memset(waterFlagsById, 0, sizeof(waterFlagsById));
}

// 0x8234AFA0 without the free
RigidBodyProbe::~RigidBodyProbe()
{
    InlineArray_Free(&shapeEntries);
}

// 0x826B9BC8
int32_t RigidBodyProbe::AddShape(uint8_t, int16_t, uint32_t, int32_t, const Vec4*, const Matrix44*, float, float, float,
                           const ProbeFaceParams*, int32_t)
{
    return 0;
}

// 0x826B9BC8
int32_t RigidBodyProbe::AddSizedShape(int16_t, int32_t, const Matrix44*, float, float, float, uint32_t,
                           const ProbeFaceParams*, const Vec4&, const Vec4&)
{
    return 0;
}

// 0x8234C710. Back to the constructor's settings, with every groupBit taken and the entries cleared.
void RigidBodyProbe::Reset()
{
    waterFlags = 0;
    usesFirstSphereOnly = 0;
    unk4C = 0;
    isEnabled = 1;
    waterCallback = RigidBodyProbe_DefaultGetWaterHeight;
    airCallback = RigidBodyProbe_DefaultGetAir;
    airDensity = g_airDensity;
    waterDensity = g_waterDensity;
    totalVolume = 0.0f;
    listenerCount = 0;
    underwaterVolume = 0.0f;
    nextGroup = 1;
    weightedUnderwaterVolume = 0.0f;
    groupMask = 0xFFFFFFFF;
    unk104 = 0.0f;
    unk70 = kZero;
    unk110 = kZero; // v77
    std::fill(std::begin(openFaceAreas), std::end(openFaceAreas), 0.0f);
    ClearList(&shapeEntries);
    std::memset(waterFlagsById, 0, sizeof(waterFlagsById));
}

// Port-only: the Xbox allocates these with Mem_Alloc and its deleting destructors free with Mem_Free.
void* RigidBodyProbe::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void RigidBodyProbe::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x8234D730
VehicleBodyProbe::VehicleBodyProbe(uint32_t entries, uint32_t capacity, uint32_t capacity2)
{
    InlineArray_Init(&shapeEntries, sizeof(RigidBodyProbeEntry), entries, 0);
    InlineArray_Init(&contacts, 128, capacity, 0);
    InlineArray_Init(&buoyancyImpulses, 48, capacity2, 0);
    InlineArray_Init(&dragImpulses, 48, capacity2, 0);
    InlineArray_Init(&liftImpulses, 48, capacity2, 0);
    InlineArray_Init(&otherImpulses, 48, capacity2, 0);
    nextEntryFlags = 1;
}

// 0x8234D7E8 without the free; the base destructor frees shapeEntries again, as on the Xbox.
VehicleBodyProbe::~VehicleBodyProbe()
{
    InlineArray_Free(&shapeEntries);
    InlineArray_Free(&contacts);
    InlineArray_Free(&buoyancyImpulses);
    InlineArray_Free(&dragImpulses);
    InlineArray_Free(&liftImpulses);
    InlineArray_Free(&otherImpulses);
}

// 0x8234D870. Clears the five lists, fills them by the flags 1, 2 and 4 the settings allow, tells the listeners
// with flag 8, then hands the lists out.
void VehicleBodyProbe::GatherForces(void* body, const Matrix44* transform, const Vec4* gravity, float deltaTime, uint8_t flags,
                        ProbeForceLists* out)
{
    const bool any = isEnabled != 0;
    const bool addsDrag = g_probeDragEnabled && (any || g_probeDragForced) && (flags & 2);
    const bool addsLift = g_probeLiftEnabled && (any || g_probeLiftForced) && (flags & 4);
    const bool addsBuoyancy = g_probeBuoyancyEnabled && (any || g_probeBuoyancyForced) && (flags & 1);
    std::memset(waterFlagsById, 0, sizeof(waterFlagsById));
    RigidBodyProbeEntry* const begin = InlineArray_Begin<RigidBodyProbeEntry>(shapeEntries);
    RigidBodyProbeEntry* const end = InlineArray_End<RigidBodyProbeEntry>(shapeEntries);
    for (RigidBodyProbeEntry* entry = begin; entry < end; ++entry)
    {
        entry->doneFlags = 0;
        entry->waterFlags = 0;
    }
    ClearList(&contacts);
    ClearList(&buoyancyImpulses);
    ClearList(&dragImpulses);
    ClearList(&liftImpulses);
    ClearList(&otherImpulses);
    spinScale = Vec4{1.0f, 1.0f, 1.0f, 0.0f};
    dampsSpin = 0;
    if (addsBuoyancy)
    {
        underwaterVolume = 0.0f;
        weightedUnderwaterVolume = 0.0f;
        RigidBodyProbe_MeasureUnderwater(this, transform, &shapeEntries, body, 1);
        RigidBodyProbe_AddBuoyancyImpulses(&shapeEntries, &buoyancyImpulses, gravity);
    }
    if (addsDrag || addsLift)
    {
        RigidBodyProbe_CollectDragContacts(this, body, transform, &shapeEntries, &contacts);
        RigidBodyProbe_AddDragAndLiftImpulses(this, &contacts, &dragImpulses, &liftImpulses);
    }

    unk104 = 0.0f;
    waterFlags = 0;
    int32_t bits = 0;
    for (RigidBodyProbeEntry* entry = begin; entry < end; ++entry)
    {
        bits |= entry->waterFlags;
        entry->lastWaterFlags = entry->waterFlags;
        entry->flags = static_cast<uint8_t>(entry->flags & ~1u);
    }
    waterFlags = bits;
    if (g_probeListenersEnabled && (flags & 8))
    {
        for (int32_t i = 0; i < listenerCount; ++i)
            listeners[i]->AdjustForces(body, transform, this, deltaTime);
    }

    const InlineArray* const lists[5] = {&contacts, &buoyancyImpulses, &dragImpulses, &liftImpulses, &otherImpulses};
    for (int32_t i = 0; i < 5; ++i)
    {
        out->lists[i].count = lists[i]->count;
        out->lists[i].data = lists[i]->data;
    }
    out->dampsSpin = dampsSpin && g_probeSpinDampingEnabled ? 1 : 0;
    out->spinScale = spinScale;
}

// 0x8234DBC8
void VehicleBodyProbe::OnForcesApplied(void* body, float deltaTime)
{
    if (!g_probeListenersEnabled)
        return;
    for (int32_t i = 0; i < listenerCount; ++i)
        listeners[i]->OnForcesApplied(body, this, deltaTime);
}

// 0x8234DC48. Adds an entry of the kind's shape, turned by rotation and placed at position; 0 when it can't.
int32_t VehicleBodyProbe::AddShape(uint8_t unk, int16_t id, uint32_t kind, int32_t shift, const Vec4* position,
                           const Matrix44* rotation, float density, float underwaterWeight, float unk5,
                           const ProbeFaceParams* faces, int32_t queriesEveryStep)
{
    const ProbeShape* const shape = kind > 11 ? &kProbeShapes[0] : ProbeShape_Get(kind);
    if (!shape)
        return 0;
    auto* const entry = static_cast<RigidBodyProbeEntry*>(InlineArray_Push(&shapeEntries));
    if (!entry)
        return 0;

    entry->unk00 = unk;
    entry->shapeKind = static_cast<uint8_t>(kind);
    entry->id = id;
    entry->mass = shape->volume * density;
    entry->volume = shape->volume;
    entry->underwaterWeight = underwaterWeight;
    entry->radii = Vec4{kVecOne.x, kVecOne.y, kVecOne.z, kVecOne.w}; // v75
    entry->position = *position;
    entry->pointsCentre = kZero; // v77; the points are added to it
    entry->pointCount = static_cast<uint8_t>(shape->pointCount);
    entry->faceCount = static_cast<int8_t>(shape->faceCount);
    entry->openFaceCount = 0;
    entry->unk43 = 0;
    entry->sphereCount = static_cast<int8_t>(shape->sphereCount);
    entry->flags = static_cast<uint8_t>(nextEntryFlags);
    if (queriesEveryStep)
        entry->flags |= 4;
    entry->waterFlags = 0;
    entry->doneFlags = 0;
    entry->lastWaterFlags = 0;
    entry->groupBit = 1u << shift;

    if (shape->pointCount > 0)
    {
        for (int32_t i = 0; i < shape->pointCount; ++i)
        {
            const Vec4 point = shape->points[i];
            hkVector4_setRotatedDir(&entry->turnedPoints[i], rotation, &point);
            entry->pointsCentre = Add(entry->pointsCentre, entry->turnedPoints[i]);
        }
        const float scale = 1.0f / static_cast<float>(shape->pointCount);
        entry->pointsCentre = Vec4{entry->pointsCentre.x * scale, entry->pointsCentre.y * scale, entry->pointsCentre.z * scale,
                            entry->pointsCentre.w * scale};
    }

    for (int32_t i = 0; i < shape->faceCount; ++i)
    {
        const ProbeShapeFace& from = shape->faces[i];
        const ProbeFaceParams& params = faces[i];
        ProbeFace& face = entry->faces[i];
        face.flags = (params.flags & 0x40) ? 0x40 : 0;
        face.pointIndices[3] = 0;
        face.pointCount = static_cast<uint16_t>(from.pointCount);
        for (int32_t k = 0; k < from.pointCount; ++k)
            face.pointIndices[k] = from.pointIndices[k];
        const Vec4 normal = from.normal;
        hkVector4_setRotatedDir(&face.normal, rotation, &normal);
        face.area = from.area * params.areaScale;
        face.dragCoefficient = params.dragCoefficient;
        hkVector4_setRotatedDir(&face.airLift, rotation, &params.airLift);
        hkVector4_setRotatedDir(&face.waterLift, rotation, &params.waterLift);
        face.airLift.w = params.airLift.w;
        face.waterLift.w = params.waterLift.w;
    }

    for (int32_t i = 0; i < shape->sphereCount; ++i)
    {
        const ProbeShapeSphere& from = shape->spheres[i];
        ProbeSphere& point = entry->spheres[i];
        point.unk24 = 0.0f;
        point.volumeFraction = from.volumeFraction;
        point.radius = from.radius;
        point.unk18 = unk5;
        const Vec4 local = from.centre;
        hkVector4_setRotatedDir(&point.centre, rotation, &local);
        point.centre = Add(point.centre, entry->position);
    }

    for (int32_t i = 0; i < shape->faceCount; ++i)
        entry->links[i] = ProbeFaceLink{0xFFFF, 0xFFFF, 0.0f};
    entry->unk4B0 = 0.0f;
    totalVolume += shape->volume;
    nextEntryFlags ^= 2;
    return 1;
}

// 0x8234DFE0. Grids the entries by position, links each face to the opposite face of the entry next to it, then sums
// the unlinked faces' area per direction.
int32_t VehicleBodyProbe::LinkFaces()
{
    RigidBodyProbeEntry* const begin = InlineArray_Begin<RigidBodyProbeEntry>(shapeEntries);
    RigidBodyProbeEntry* const end = InlineArray_End<RigidBodyProbeEntry>(shapeEntries);
    if (shapeEntries.count)
    {
        static const Vec4 kHalf{0.5f, 0.5f, 0.5f, 0.0f}; // A function static on the Xbox too.
        Vec4 low = Sub(begin->position, kHalf);
        Vec4 high = Add(begin->position, kHalf);
        for (RigidBodyProbeEntry* entry = begin + 1; entry < end; ++entry)
        {
            const Vec4 a = Sub(entry->position, kHalf);
            const Vec4 b = Add(entry->position, kHalf);
            low = Vec4{std::min(low.x, a.x), std::min(low.y, a.y), std::min(low.z, a.z), std::min(low.w, a.w)};
            high = Vec4{std::max(high.x, b.x), std::max(high.y, b.y), std::max(high.z, b.z), std::max(high.w, b.w)};
        }
        gridMin = low;
        gridMax = high;
        const Vec4 extent = Sub(high, low);
        const int32_t sizeX = static_cast<int32_t>(extent.x + 0.5f);
        const int32_t sizeY = static_cast<int32_t>(extent.y + 0.5f);
        const int32_t sizeZ = static_cast<int32_t>(extent.z + 0.5f);
        const int32_t cells = sizeZ * sizeY * sizeX;
        auto* const grid = static_cast<uint16_t*>(Mem_Alloc(static_cast<uint32_t>(2 * cells)));
        for (int32_t i = 0; i < cells; ++i)
            grid[i] = 0xFFFF;
        uint16_t index = 0;
        for (RigidBodyProbeEntry* entry = begin; entry < end; ++entry)
        {
            const uint8_t x = static_cast<uint8_t>(static_cast<int32_t>(entry->position.x - low.x));
            const uint8_t y = static_cast<uint8_t>(static_cast<int32_t>(entry->position.y - low.y));
            const uint8_t z = static_cast<uint8_t>(static_cast<int32_t>(entry->position.z - low.z));
            entry->gridCell[0] = x;
            entry->gridCell[1] = y;
            entry->gridCell[2] = z;
            grid[(y * sizeZ + z) * sizeX + x] = index++;
        }

        uint16_t entryIndex = 0;
        for (RigidBodyProbeEntry* entry = begin; entry < end; ++entry, ++entryIndex)
        {
            for (int32_t j = 0; j < entry->faceCount; ++j)
            {
                ProbeFace& face = entry->faces[j];
                ProbeFaceLink& link = entry->links[j];
                const Vec4& normal = face.normal;
                if (normal.x < -0.001f)
                    face.flags |= 1;
                else if (normal.x > 0.001f)
                    face.flags |= 2;
                if (normal.y < -0.001f)
                    face.flags |= 4;
                else if (normal.y > 0.001f)
                    face.flags |= 8;
                if (normal.z < -0.001f)
                    face.flags |= 0x10;
                else if (normal.z > 0.001f)
                    face.flags |= 0x20;
                if (link.neighbour != 0xFFFF)
                    continue;

                const float ax = std::fabs(normal.x);
                const float ay = std::fabs(normal.y);
                const float az = std::fabs(normal.z);
                int32_t axis;
                if (ax >= ay)
                    axis = ax >= az ? 0 : 2;
                else
                    axis = ay >= az ? 1 : 2;
                int32_t step[3] = {0, 0, 0};
                step[axis] = (&normal.x)[axis] >= 0.0f ? 1 : -1;
                const int32_t x = entry->gridCell[0] + step[0];
                const int32_t y = entry->gridCell[1] + step[1];
                const int32_t z = entry->gridCell[2] + step[2];
                uint32_t neighbour = 0xFFFF;
                if (x >= 0 && x < sizeX && y >= 0 && y < sizeY && z >= 0 && z < sizeZ)
                    neighbour = grid[(y * sizeZ + z) * sizeX + x];

                if (face.airLift.w <= 0.01f && neighbour != 0xFFFF)
                {
                    auto* const other =
                        reinterpret_cast<RigidBodyProbeEntry*>(shapeEntries.data + shapeEntries.elementSize * neighbour);
                    for (int32_t k = 0; k < other->faceCount; ++k)
                    {
                        ProbeFace& facing = other->faces[k];
                        if (Dot3(facing.normal, normal) >= -0.99f)
                            continue;
                        const float shared = face.area - facing.area >= 0.0f ? facing.area : face.area;
                        ProbeFaceLink& back = other->links[k];
                        back.sharedArea = shared;
                        link.sharedArea = shared;
                        link.neighbourFace = static_cast<uint16_t>(k);
                        back.neighbourFace = static_cast<uint16_t>(j);
                        link.neighbour = static_cast<uint16_t>(neighbour);
                        back.neighbour = entryIndex;
                        break;
                    }
                }
                if (link.neighbour == 0xFFFF)
                {
                    ++entry->openFaceCount;
                    face.flags |= 0x80;
                }
            }
        }
        Mem_Free(grid);
    }

    for (int32_t i = 0; i < 6; ++i)
    {
        const int32_t direction = kDirections[i];
        const uint32_t wanted = static_cast<uint32_t>(direction) | 0x80;
        float sum = 0.0f;
        for (const RigidBodyProbeEntry* entry = begin; entry < end; ++entry)
        {
            if (entry->unk00 == 2 || entry->openFaceCount <= 0 || !(groupMask & entry->groupBit) || entry->faceCount <= 0)
                continue;
            for (int32_t j = 0; j < entry->faceCount; ++j)
            {
                const ProbeFace& face = entry->faces[j];
                if ((face.flags & wanted) != wanted || direction <= 0)
                    continue;
                float component;
                if (direction <= 2)
                    component = face.normal.x;
                else if (direction == 4 || direction == 8)
                    component = face.normal.y;
                else if (direction == 16 || direction == 32)
                    component = face.normal.z;
                else
                    continue;
                sum += std::fabs(face.area * component);
            }
        }
        openFaceAreas[i] = sum;
    }
    return 1;
}

// 0x8234E5E0
InlineArray* VehicleBodyProbe::GetImpulseList(uint32_t which)
{
    switch (which)
    {
    case 0:
        return &buoyancyImpulses;
    case 1:
        return &dragImpulses;
    case 2:
        return &liftImpulses;
    case 3:
        return &otherImpulses;
    default:
        return nullptr;
    }
}

namespace
{
// 0x8234D410. Damps the body's vertical speed by the share of it under water, and scales spinScale down with it.
void BoxBodyProbe_DampInWater(BoxBodyProbe* probe, void* body)
{
    const Vec4 up{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w}; // g_axisY
    const float share = probe->underwaterVolume / probe->totalVolume;
    const float speed = Dot3(HavokRigidBody_LinearVelocity(body), up);
    const float mass = hkpRigidBody_getMass(HavokEntity_Motion(body));
    const Vec4 impulse = Scale(up, -(mass * share * probe->verticalDamping * speed));
    RigidBodyProbe_AddLinearImpulse(probe, 3, -5, &impulse);
    if (probe->totalVolume > 0.0f)
    {
        const float scale = 1.0f - (1.0f - probe->underwaterSpinScale) * share;
        probe->dampsSpin = 1;
        probe->spinScale = Vec4{probe->spinScale.x * scale, probe->spinScale.y * scale, probe->spinScale.z * scale, 0.0f};
    }
}

// 0x8234D548. Scales list 0's lift down so this step it can't speed the body up against gravity past 6 a second.
void BoxBodyProbe_CapBuoyancy(BoxBodyProbe* probe, void* body, float deltaTime)
{
    const Vec4 gravity = HavokWorld_Gravity(HavokEntity_World(body));
    const float strength = Length3(gravity);
    if (strength <= 0.0f)
        return;
    Vec4 lift;
    const float total = RigidBodyProbe_GetBuoyancy(probe, &lift);
    if (total <= 0.0f)
        return;
    const Vec4 velocity = HavokRigidBody_LinearVelocity(body);
    const float mass = hkpRigidBody_getMass(HavokEntity_Motion(body));
    const float falling = Dot3(velocity, Scale(gravity, 1.0f / strength));
    const float allowed = (6.0f - -falling) / deltaTime * mass + strength * mass;
    float scale = 0.0f;
    if (allowed > 0.0f)
    {
        scale = (total - allowed >= 0.0f ? allowed : total) / total;
        if (scale >= 1.0f)
            return;
    }
    InlineArray* const list = probe->GetImpulseList(0);
    if (!list)
        return;
    ProbeImpulse* const end = InlineArray_End<ProbeImpulse>(*list);
    for (ProbeImpulse* impulse = InlineArray_Begin<ProbeImpulse>(*list); impulse < end; ++impulse)
    {
        if ((impulse->flags & 2) || impulse->length <= 0.0f)
            continue;
        impulse->length *= scale;
        impulse->impulse = Scale(impulse->impulse, scale);
    }
}

// 0x8234ECB8. As RigidBodyProbe_MeasureUnderwater for a sphere entry: the cap of it under water and that cap's centre.
void SphereBodyProbe_MeasureUnderwater(SphereBodyProbe* probe, const Matrix44* transform, InlineArray* entries, void* body)
{
    constexpr float kThirdPi = 1.0471976f;
    RigidBodyProbeEntry* const end = InlineArray_End<RigidBodyProbeEntry>(*entries);
    for (RigidBodyProbeEntry* entry = InlineArray_Begin<RigidBodyProbeEntry>(*entries); entry < end; ++entry)
    {
        RigidBodyProbe_QueryEntryWater(probe, entry, transform, body);
        ProbeSphere& first = entry->spheres[0];
        first.underwaterCentre = first.worldCentre;
        if (first.worldCentre.y - first.radius < first.waterHeight && (entry->groupBit & probe->groupMask))
        {
            if (first.radius + first.worldCentre.y > first.waterHeight)
            {
                const float depth = first.waterHeight - (first.worldCentre.y - first.radius);
                const float radius = entry->radii.x;
                first.underwaterVolume = (depth * radius * 3.0f - depth * depth) * depth * kThirdPi;
                const float rest = radius * 2.0f - depth;
                const float shift = -(rest * rest * 3.0f / ((radius * 3.0f - depth) * 4.0f));
                first.underwaterCentre = MulAdd(first.waterPlane, shift, first.underwaterCentre);
            }
            else
            {
                first.underwaterVolume = entry->volume;
            }
        }
        else
        {
            first.underwaterVolume = 0.0f;
        }

        if (first.underwaterVolume > 0.0f)
        {
            entry->waterFlags |= 1;
            if (first.underwaterVolume < entry->volume)
                entry->waterFlags |= 2;
            probe->underwaterVolume += first.underwaterVolume;
            probe->weightedUnderwaterVolume = entry->underwaterWeight * first.underwaterVolume + probe->weightedUnderwaterVolume;
        }
    }
}

// 0x8234EE60. Drag on each sphere entry: the part under water against the water's push, the rest against airCallback's;
// dragImpulses gets the drag, liftImpulses the pull along the first face's waterLift or airLift.
void SphereBodyProbe_AddDragAndLift(SphereBodyProbe* probe, void* body, const Matrix44* transform)
{
    RigidBodyProbeEntry* const end = InlineArray_End<RigidBodyProbeEntry>(probe->shapeEntries);
    for (RigidBodyProbeEntry* entry = InlineArray_Begin<RigidBodyProbeEntry>(probe->shapeEntries); entry < end; ++entry)
    {
        RigidBodyProbe_QueryEntryWater(probe, entry, transform, body);
        ProbeSphere& first = entry->spheres[0];
        float value;
        Vec4 push;
        probe->airCallback(probe->ownerWorld, body, &first.worldCentre, first.radius, &value, &push);
        for (int32_t i = 0; i < 2; ++i)
        {
            const float amount = i ? entry->volume - first.underwaterVolume : first.underwaterVolume;
            if (amount <= 0.0f)
                continue;
            entry->waterFlags |= 4;
            const Vec4 point = first.worldCentre;
            const float drag = entry->faces[0].dragCoefficient;
            const Vec4 velocity = HavokRigidBody_LinearVelocity(body);
            float density;
            Vec4 direction;
            uint32_t flags;
            Vec4 relative;
            if (i)
            {
                density = value;
                direction = entry->faces[0].airLift;
                flags = 0;
                relative = Sub(velocity, push);
            }
            else
            {
                density = first.waterDensity;
                direction = entry->faces[0].waterLift;
                flags = 4;
                relative = Sub(velocity, first.waterPush);
            }
            const float area = amount / entry->volume * (entry->radii.x * entry->radii.x * 3.1415927f);
            const float speed = Length3(relative);
            const float k = area * drag * density * -0.5f;
            const Vec4 impulse{std::fabs(relative.x) * relative.x * k, std::fabs(relative.y) * relative.y * k,
                               std::fabs(relative.z) * relative.z * k, 0.0f};
            ProbeImpulse_AddToList(&probe->dragImpulses, entry->id, &point, &impulse, flags);
            if (direction.w != 0.0f && speed * speed * area * density * 0.5f > 0.1f)
            {
                const Vec4 pull = Scale(direction, 1.0f / direction.w);
                ProbeImpulse_AddToList(&probe->liftImpulses, entry->id, &point, &pull, flags);
            }
        }
    }
}

// 0x8234F108. BoxBodyProbe_DampInWater with SphereBodyProbe's verticalDamping and underwaterSpinScale.
void SphereBodyProbe_DampInWater(SphereBodyProbe* probe, void* body)
{
    const Vec4 up{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w}; // g_axisY
    const float share = probe->underwaterVolume / probe->totalVolume;
    const float speed = Dot3(HavokRigidBody_LinearVelocity(body), up);
    const float mass = hkpRigidBody_getMass(HavokEntity_Motion(body));
    const Vec4 impulse = Scale(up, -(mass * share * probe->verticalDamping * speed));
    RigidBodyProbe_AddLinearImpulse(probe, 3, -5, &impulse);
    if (probe->totalVolume > 0.0f)
    {
        const float scale = 1.0f - (1.0f - probe->underwaterSpinScale) * share;
        probe->dampsSpin = 1;
        probe->spinScale = Vec4{probe->spinScale.x * scale, probe->spinScale.y * scale, probe->spinScale.z * scale, 0.0f};
    }
}

// The density the lift is worked out with: 70 with flag 1, the entry's own with flag 2, else 35 (flt_82DA28A0).
float LiftDensity(const RigidBodyProbeEntry* entry, uint32_t flags)
{
    if (flags & 1)
        return 70.0f; // flt_821089D4
    if (flags & 2)
        return entry->mass / entry->volume;
    return 35.0f;
}
} // namespace

// 0x8234C5C0
float RigidBodyProbe_GetBuoyancy(RigidBodyProbe* probe, Vec4* out)
{
    Vec4 sum = kZero; // v77
    if (InlineArray* const list = probe->GetImpulseList(0))
    {
        ProbeImpulse* const end = InlineArray_End<ProbeImpulse>(*list);
        for (ProbeImpulse* impulse = InlineArray_Begin<ProbeImpulse>(*list); impulse < end;
             ++impulse)
        {
            if (!(impulse->flags & 2))
                sum = Add(sum, impulse->impulse);
        }
    }
    *out = sum;
    return Length3(sum);
}

// 0x8234C6A0
void ProbeImpulse_ScaleList(InlineArray* list, float scale)
{
    ProbeImpulse* const end = InlineArray_End<ProbeImpulse>(*list);
    for (ProbeImpulse* impulse = InlineArray_Begin<ProbeImpulse>(*list); impulse < end; ++impulse)
    {
        if (impulse->length <= 0.0f)
            continue;
        impulse->length *= scale;
        impulse->impulse = Scale(impulse->impulse, scale);
    }
}

// 0x8234C9B0
BoxBodyProbe::BoxBodyProbe()
{
    InlineArray_Init(&shapeEntries, sizeof(RigidBodyProbeEntry), 1, 0);
    InlineArray_Init(&contacts, sizeof(ProbeContact), 12, 0);
    InlineArray_Init(&buoyancyImpulses, sizeof(ProbeImpulse), 8, 0);
    InlineArray_Init(&dragImpulses, sizeof(ProbeImpulse), 12, 0);
    InlineArray_Init(&liftImpulses, sizeof(ProbeImpulse), 12, 0);
    InlineArray_Init(&otherImpulses, sizeof(ProbeImpulse), 8, 0);
    verticalDamping = 5.0f;
    underwaterSpinScale = 0.95f;
}

// 0x8234CA80 without the free; the base destructor frees shapeEntries.
BoxBodyProbe::~BoxBodyProbe()
{
    InlineArray_Free(&contacts);
    InlineArray_Free(&buoyancyImpulses);
    InlineArray_Free(&dragImpulses);
    InlineArray_Free(&liftImpulses);
    InlineArray_Free(&otherImpulses);
}

// 0x8234CB10. As VehicleBodyProbe's for the one entry, then the damping and the lift cap; the listeners are told
// whatever the flags.
void BoxBodyProbe::GatherForces(void* body, const Matrix44* transform, const Vec4* gravity, float deltaTime, uint8_t flags,
                        ProbeForceLists* out)
{
    const bool any = isEnabled != 0;
    const bool addsDrag = g_probeDragEnabled && (any || g_probeDragForced) && (flags & 2);
    const bool addsLift = g_probeLiftEnabled && (any || g_probeLiftForced) && (flags & 4);
    const bool addsBuoyancy = g_probeBuoyancyEnabled && (any || g_probeBuoyancyForced) && (flags & 1);
    InlineArray* const lists[5] = {&contacts, &buoyancyImpulses, &dragImpulses, &liftImpulses, &otherImpulses};
    RigidBodyProbeEntry* const entry = InlineArray_Begin<RigidBodyProbeEntry>(shapeEntries);
    if (entry && shapeEntries.count)
    {
        entry->doneFlags = 0;
        entry->waterFlags = 0;
        for (InlineArray* list : lists)
            ClearList(list);
        spinScale = Vec4{1.0f, 1.0f, 1.0f, 0.0f}; // unk_82160BA0
        dampsSpin = 0;
        if (addsBuoyancy)
        {
            underwaterVolume = 0.0f;
            weightedUnderwaterVolume = 0.0f;
            RigidBodyProbe_MeasureUnderwater(this, transform, &shapeEntries, body, 0);
            RigidBodyProbe_AddBuoyancyImpulses(&shapeEntries, &buoyancyImpulses, gravity);
        }
        if (addsDrag || addsLift)
        {
            RigidBodyProbe_CollectDragContacts(this, body, transform, &shapeEntries, &contacts);
            RigidBodyProbe_AddDragAndLiftImpulses(this, &contacts, &dragImpulses, &liftImpulses);
        }

        unk104 = 0.0f;
        waterFlags = static_cast<int16_t>(entry->waterFlags);
        entry->flags = static_cast<uint8_t>(entry->flags & ~1u);
        entry->lastWaterFlags = entry->waterFlags;
        if (waterFlags & 1)
            BoxBodyProbe_DampInWater(this, body);
        if (g_probeListenersEnabled)
        {
            for (int32_t i = 0; i < listenerCount; ++i)
                listeners[i]->AdjustForces(body, transform, this, deltaTime);
        }
        BoxBodyProbe_CapBuoyancy(this, body, deltaTime);
        for (int32_t i = 0; i < 5; ++i)
            out->lists[i].count = lists[i]->count;
    }
    else
    {
        for (int32_t i = 0; i < 5; ++i)
            out->lists[i].count = 0;
    }
    for (int32_t i = 0; i < 5; ++i)
        out->lists[i].data = lists[i]->data;
    out->dampsSpin = dampsSpin && g_probeSpinDampingEnabled ? 1 : 0;
    out->spinScale = spinScale;
}

// 0x824E3AD0
void BoxBodyProbe::OnForcesApplied(void*, float)
{
}

// 0x8234CE38. Makes the one entry a box of size: its points, its faces, a sphere around it and four inside it across
// its two longest sides, lifting with the volume the flags' density gives.
int32_t BoxBodyProbe::AddSizedShape(int16_t id, int32_t shift, const Matrix44* rotation, float density, float underwaterWeight, float,
                           uint32_t flags, const ProbeFaceParams* faces, const Vec4& size, const Vec4& centre)
{
    auto* const entry = shapeEntries.count ? InlineArray_Begin<RigidBodyProbeEntry>(shapeEntries)
                                    : static_cast<RigidBodyProbeEntry*>(InlineArray_Push(&shapeEntries));
    const ProbeShape* const shape = ProbeShape_Get(11);
    entry->underwaterWeight = underwaterWeight;
    entry->pointsCentre = kZero; // v77
    entry->unk00 = 0;
    entry->shapeKind = 11;
    entry->position = kZero;
    entry->id = id;
    entry->volume = size.z * size.y * size.x;
    entry->mass = entry->volume * density;
    entry->pointCount = static_cast<uint8_t>(shape->pointCount);
    entry->faceCount = static_cast<int8_t>(shape->faceCount);
    entry->openFaceCount = static_cast<int8_t>(shape->faceCount);
    entry->unk43 = static_cast<uint8_t>(shape->faceCount);
    entry->sphereCount = static_cast<int8_t>(shape->sphereCount);
    entry->flags = 1;
    entry->doneFlags = 0;
    entry->waterFlags = 0;
    entry->lastWaterFlags = 0;
    entry->groupBit = 1u << shift;

    for (int32_t i = 0; i < shape->pointCount; ++i)
    {
        const Vec4 scaled = Mul(shape->points[i], size);
        hkVector4_setRotatedDir(&entry->turnedPoints[i], rotation, &scaled);
        entry->turnedPoints[i] = Add(entry->turnedPoints[i], centre);
    }

    for (int32_t i = 0; i < shape->faceCount; ++i)
    {
        const ProbeShapeFace& from = shape->faces[i];
        const ProbeFaceParams& params = faces[i];
        ProbeFace& face = entry->faces[i];
        face.flags = (params.flags & 0x40) ? 0x40 : 0;
        face.flags |= 0x80;
        face.pointCount = static_cast<uint16_t>(from.pointCount);
        face.pointIndices[3] = 0;
        for (int32_t k = 0; k < from.pointCount; ++k)
            face.pointIndices[k] = from.pointIndices[k];
        const Vec4 normal = from.normal;
        hkVector4_setRotatedDir(&face.normal, rotation, &normal);
        face.area = params.areaScale * from.area;
        face.dragCoefficient = params.dragCoefficient;
        hkVector4_setRotatedDir(&face.airLift, rotation, &params.airLift);
        hkVector4_setRotatedDir(&face.waterLift, rotation, &params.waterLift);
        face.airLift.w = params.airLift.w;
        face.waterLift.w = params.waterLift.w;
    }

    const float volume = entry->mass / LiftDensity(entry, flags);
    const float radius = static_cast<float>(std::pow(static_cast<double>(volume * 0.25f * 0.23873241f),
                                                     0.3333334028720856));
    // The four small spheres sit a quarter of the way in across the two longest sides.
    const float x = size.x;
    const float y = size.y;
    const float z = size.z;
    Vec4 corner;
    Vec4 stepA;
    Vec4 stepB;
    if (x <= y && x <= z)
    {
        corner = Vec4{0.0f, y * -0.25f, z * -0.25f, 0.0f};
        stepA = Vec4{0.0f, 0.0f, z * 0.5f, 0.0f};
        stepB = Vec4{0.0f, y * 0.5f, 0.0f, 0.0f};
    }
    else if (y <= z)
    {
        corner = Vec4{x * -0.25f, 0.0f, z * -0.25f, 0.0f};
        stepA = Vec4{x * 0.5f, 0.0f, 0.0f, 0.0f};
        stepB = Vec4{0.0f, 0.0f, z * 0.5f, 0.0f};
    }
    else
    {
        corner = Vec4{x * -0.25f, y * -0.25f, 0.0f, 0.0f};
        stepA = Vec4{x * 0.5f, 0.0f, 0.0f, 0.0f};
        stepB = Vec4{0.0f, y * 0.5f, 0.0f, 0.0f};
    }

    ProbeSphere& first = entry->spheres[0];
    first.underwaterVolume = 0.0f;
    first.unk24 = 0.0f;
    entry->sphereCount = 5;
    first.unk18 = 1.0f;
    first.centre = kZero;
    first.radius = Length3(corner) + radius;
    first.volumeFraction = first.radius * first.radius * first.radius * 4.1887903f / volume;
    hkVector4_setRotatedDir(&first.centre, rotation, &kZero);
    first.centre = Add(first.centre, centre);
    entry->spheres[1].centre = corner;
    entry->spheres[2].centre = Add(corner, stepA);
    entry->spheres[3].centre = Add(corner, stepB);
    entry->spheres[4].centre = Add(Add(corner, stepB), stepA);
    for (int32_t i = 1; i < 5; ++i)
    {
        ProbeSphere& point = entry->spheres[i];
        point.underwaterVolume = 0.0f;
        point.unk24 = 0.0f;
        point.radius = radius;
        point.volumeFraction = 0.25f; // flt_82108AAC
        point.unk18 = 1.0f;
        const Vec4 local = point.centre;
        hkVector4_setRotatedDir(&point.centre, rotation, &local);
        point.centre = Add(point.centre, centre);
    }

    entry->volume = volume;
    for (int32_t i = 0; i < shape->faceCount; ++i)
        entry->links[i] = ProbeFaceLink{0xFFFF, 0xFFFF, 0.0f};
    entry->unk4B0 = 0.0f;
    totalVolume += volume;
    return 1;
}

// 0x826B9BD0
int32_t BoxBodyProbe::LinkFaces()
{
    return 1;
}

// 0x8234E5E0
InlineArray* BoxBodyProbe::GetImpulseList(uint32_t which)
{
    switch (which)
    {
    case 0:
        return &buoyancyImpulses;
    case 1:
        return &dragImpulses;
    case 2:
        return &liftImpulses;
    case 3:
        return &otherImpulses;
    default:
        return nullptr;
    }
}

// 0x8234E840
SphereBodyProbe::SphereBodyProbe()
{
    InlineArray_Init(&shapeEntries, sizeof(RigidBodyProbeEntry), 1, 0);
    InlineArray_Init(&buoyancyImpulses, sizeof(ProbeImpulse), 2, 0);
    InlineArray_Init(&dragImpulses, sizeof(ProbeImpulse), 2, 0);
    InlineArray_Init(&liftImpulses, sizeof(ProbeImpulse), 2, 0);
    InlineArray_Init(&otherImpulses, sizeof(ProbeImpulse), 4, 0);
    verticalDamping = 5.0f;
    underwaterSpinScale = 0.95f;
}

// 0x8234E8F8 without the free; the base destructor frees shapeEntries.
SphereBodyProbe::~SphereBodyProbe()
{
    InlineArray_Free(&buoyancyImpulses);
    InlineArray_Free(&dragImpulses);
    InlineArray_Free(&liftImpulses);
    InlineArray_Free(&otherImpulses);
}

// 0x8234E980. As BoxBodyProbe's with the sphere steps and no lift cap; out's first list stays empty.
void SphereBodyProbe::GatherForces(void* body, const Matrix44* transform, const Vec4* gravity, float deltaTime, uint8_t flags,
                        ProbeForceLists* out)
{
    const bool any = isEnabled != 0;
    const bool addsDrag = g_probeDragEnabled && (any || g_probeDragForced) && (flags & 2);
    const bool addsLift = g_probeLiftEnabled && (any || g_probeLiftForced) && (flags & 4);
    const bool addsBuoyancy = g_probeBuoyancyEnabled && (any || g_probeBuoyancyForced) && (flags & 1);
    InlineArray* const lists[4] = {&buoyancyImpulses, &dragImpulses, &liftImpulses, &otherImpulses};
    if (shapeEntries.count)
    {
        RigidBodyProbeEntry* const begin = InlineArray_Begin<RigidBodyProbeEntry>(shapeEntries);
        RigidBodyProbeEntry* const end = InlineArray_End<RigidBodyProbeEntry>(shapeEntries);
        for (RigidBodyProbeEntry* entry = begin; entry < end; ++entry)
        {
            entry->doneFlags = 0;
            entry->waterFlags = 0;
        }
        for (InlineArray* list : lists)
            ClearList(list);
        spinScale = Vec4{1.0f, 1.0f, 1.0f, 0.0f}; // unk_82160BA0
        dampsSpin = 0;
        if (addsBuoyancy)
        {
            underwaterVolume = 0.0f;
            weightedUnderwaterVolume = 0.0f;
            SphereBodyProbe_MeasureUnderwater(this, transform, &shapeEntries, body);
            RigidBodyProbe_AddBuoyancyImpulses(&shapeEntries, &buoyancyImpulses, gravity);
        }
        if (addsDrag || addsLift)
            SphereBodyProbe_AddDragAndLift(this, body, transform);

        unk104 = 0.0f;
        waterFlags = 0;
        for (RigidBodyProbeEntry* entry = begin; entry < end; ++entry)
        {
            entry->lastWaterFlags = entry->waterFlags;
            entry->flags = static_cast<uint8_t>(entry->flags & 0xFE);
            waterFlags |= static_cast<int16_t>(entry->waterFlags);
        }
        if (waterFlags & 1)
            SphereBodyProbe_DampInWater(this, body);
        if (g_probeListenersEnabled)
        {
            for (int32_t i = 0; i < listenerCount; ++i)
                listeners[i]->AdjustForces(body, transform, this, deltaTime);
        }
        for (int32_t i = 0; i < 4; ++i)
            out->lists[i + 1].count = lists[i]->count;
    }
    else
    {
        for (int32_t i = 0; i < 4; ++i)
            out->lists[i + 1].count = 0;
    }
    out->lists[0].data = nullptr;
    out->lists[0].count = 0;
    for (int32_t i = 0; i < 4; ++i)
        out->lists[i + 1].data = lists[i]->data;
    out->dampsSpin = dampsSpin && g_probeSpinDampingEnabled ? 1 : 0;
    out->spinScale = spinScale;
}

// 0x824E3AD0
void SphereBodyProbe::OnForcesApplied(void*, float)
{
}

// 0x8234F240. Makes the one entry a sphere of radii size, its first point a sphere of the volume the flags' density
// gives.
int32_t SphereBodyProbe::AddSizedShape(int16_t id, int32_t shift, const Matrix44* rotation, float density, float underwaterWeight, float,
                           uint32_t flags, const ProbeFaceParams* faces, const Vec4& size, const Vec4& centre)
{
    auto* const entry = shapeEntries.count ? InlineArray_Begin<RigidBodyProbeEntry>(shapeEntries)
                                    : static_cast<RigidBodyProbeEntry*>(InlineArray_Push(&shapeEntries));
    const ProbeShape* const shape = ProbeShape_Get(0);
    entry->underwaterWeight = underwaterWeight;
    entry->id = id;
    entry->unk00 = 0;
    entry->position = centre;
    entry->shapeKind = 10;
    entry->volume = size.z * size.y * size.x * 4.1887903f;
    entry->mass = entry->volume * density;
    entry->pointsCentre = kZero;
    entry->radii = size;
    entry->pointCount = static_cast<uint8_t>(shape->pointCount);
    entry->faceCount = static_cast<int8_t>(shape->faceCount);
    entry->openFaceCount = 0;
    entry->unk43 = 0;
    entry->sphereCount = 1;
    entry->flags = 1;
    entry->doneFlags = 0;
    entry->waterFlags = 0;
    entry->lastWaterFlags = 0;
    entry->groupBit = 1u << shift;

    for (int32_t i = 0; i < shape->pointCount; ++i)
    {
        const Vec4 point = shape->points[i];
        hkVector4_setRotatedDir(&entry->turnedPoints[i], rotation, &point);
        entry->turnedPoints[i] = Add(Mul(size, entry->turnedPoints[i]), centre);
    }

    for (int32_t i = 0; i < shape->faceCount; ++i)
    {
        const ProbeShapeFace& from = shape->faces[i];
        const ProbeFaceParams& params = faces[i];
        ProbeFace& face = entry->faces[i];
        face.flags = static_cast<uint16_t>(params.flags & 0x40);
        face.pointCount = static_cast<uint16_t>(from.pointCount);
        for (int32_t k = 0; k < from.pointCount; ++k)
            face.pointIndices[k] = from.pointIndices[k];
        const Vec4 normal = from.normal;
        hkVector4_setRotatedDir(&face.normal, rotation, &normal);
        face.area = from.area * params.areaScale;
        face.dragCoefficient = params.dragCoefficient;
        hkVector4_setRotatedDir(&face.airLift, rotation, &params.airLift);
        hkVector4_setRotatedDir(&face.waterLift, rotation, &params.waterLift);
        face.airLift.w = params.airLift.w;
        face.waterLift.w = params.waterLift.w;
    }

    const float volume = entry->mass / LiftDensity(entry, flags);
    ProbeSphere& first = entry->spheres[0];
    first.radius = static_cast<float>(std::pow(static_cast<double>(volume * 0.23873241f), 0.3333334028720856));
    first.volumeFraction = volume;
    entry->volume = volume;
    first.underwaterVolume = 0.0f;
    first.unk24 = 0.0f;
    first.unk18 = 1.0f;
    first.centre = centre;
    for (int32_t i = 0; i < shape->faceCount; ++i)
        entry->links[i] = ProbeFaceLink{0xFFFF, 0xFFFF, 0.0f};
    entry->unk4B0 = 0.0f;
    totalVolume = entry->volume;
    return 1;
}

// 0x826B9BD0
int32_t SphereBodyProbe::LinkFaces()
{
    return 1;
}

// 0x8234F580
InlineArray* SphereBodyProbe::GetImpulseList(uint32_t which)
{
    switch (which)
    {
    case 0:
        return &buoyancyImpulses;
    case 1:
        return &dragImpulses;
    case 2:
        return &liftImpulses;
    case 3:
        return &otherImpulses;
    default:
        return nullptr;
    }
}

// 0x8234C4F8
int32_t RigidBodyProbe_AddAngularImpulse(RigidBodyProbe* probe, int32_t id, const Vec4* impulse)
{
    InlineArray* const list = probe->GetImpulseList(3);
    if (!list)
        return 0;
    auto* const entry = static_cast<ProbeImpulse*>(InlineArray_Push(list));
    if (!entry)
        return 0;
    entry->id = id;
    entry->length = std::sqrt(Dot3(*impulse, *impulse));
    entry->flags = 2;
    entry->impulse = *impulse;
    entry->point = kZero;
    return 1;
}

// 0x8234C430
int32_t RigidBodyProbe_AddLinearImpulse(RigidBodyProbe* probe, uint32_t which, int32_t id, const Vec4* impulse)
{
    InlineArray* const list = probe->GetImpulseList(which);
    if (!list)
        return 0;
    auto* const entry = static_cast<ProbeImpulse*>(InlineArray_Push(list));
    if (!entry)
        return 0;
    entry->id = id;
    entry->length = std::sqrt(Dot3(*impulse, *impulse));
    entry->flags = 1;
    entry->point = kZero;
    entry->impulse = *impulse;
    return 1;
}

// 0x8234BE68
int32_t ProbeImpulse_AddToList(InlineArray* list, int32_t id, const Vec4* point, const Vec4* impulse, uint32_t flags)
{
    auto* const entry = static_cast<ProbeImpulse*>(InlineArray_Push(list));
    if (!entry)
        return 0;
    entry->id = id;
    entry->length = Length3(*impulse);
    entry->flags = flags;
    entry->point = *point;
    entry->impulse = *impulse;
    return 1;
}

// 0x8234C258. Moves the entry's centre and first point by the body and asks its waterCallback for the water there,
// each once a step.
void RigidBodyProbe_QueryEntryWater(RigidBodyProbe* probe, RigidBodyProbeEntry* entry, const Matrix44* transform,
                                 void* body)
{
    if (!(entry->doneFlags & 4))
    {
        const Vec4 centre = Add(entry->pointsCentre, entry->position);
        hkVector4_setTransformedPos(&entry->worldCentre, transform, &centre);
        entry->doneFlags |= 4;
    }
    if (entry->doneFlags & 0x80)
        return;
    ProbeSphere& first = entry->spheres[0];
    hkVector4_setTransformedPos(&first.worldCentre, transform, &first.centre);
    entry->flags = static_cast<uint8_t>(entry->flags ^ 2);
    if (entry->flags & 7)
        probe->waterCallback(probe->ownerWorld, body, &first.worldCentre, &first.waterHeight, &first.waterDensity, &first.waterPlane, &first.waterPush);
    entry->doneFlags |= 0x80;
}

// 0x8234B730. How much of each entry's spheres is under water and the centre of that, adding up the lift in the
// probe's underwaterVolume and weightedUnderwaterVolume; with useEntryCentre, that centre is the entry's.
void RigidBodyProbe_MeasureUnderwater(RigidBodyProbe* probe, const Matrix44* transform, InlineArray* entries, void* body,
                                 int32_t useEntryCentre)
{
    constexpr float kThirdPi = 1.0471976f;
    RigidBodyProbeEntry* const end = InlineArray_End<RigidBodyProbeEntry>(*entries);
    for (RigidBodyProbeEntry* entry = InlineArray_Begin<RigidBodyProbeEntry>(*entries); entry < end; ++entry)
    {
        ProbeSphere& first = entry->spheres[0];
        RigidBodyProbe_QueryEntryWater(probe, entry, transform, body);
        first.underwaterCentre = first.worldCentre;
        if (first.worldCentre.y - first.radius < first.waterHeight && (entry->groupBit & probe->groupMask))
        {
            if (first.worldCentre.y + first.radius > first.waterHeight)
            {
                if (entry->sphereCount == 1 || probe->usesFirstSphereOnly)
                {
                    // A spherical cap; its centre sits below the sphere's along the plane.
                    const float r = first.radius;
                    const float depth = first.waterHeight - (first.worldCentre.y - r);
                    const float rest = r * 2.0f - depth;
                    first.underwaterVolume = (depth * r * 3.0f - depth * depth) * depth * kThirdPi / first.volumeFraction;
                    const float shift = -(rest * rest * 3.0f / ((r * 3.0f - depth) * 4.0f));
                    first.underwaterCentre = MulAdd(first.waterPlane, shift, first.underwaterCentre);
                }
                else
                {
                    first.underwaterVolume = 0.0f;
                    for (int32_t i = 1; i < entry->sphereCount; ++i)
                    {
                        ProbeSphere& point = entry->spheres[i];
                        hkVector4_setTransformedPos(&point.worldCentre, transform, &point.centre);
                        point.underwaterCentre = point.worldCentre;
                        const float r = point.radius;
                        if (!(point.worldCentre.y - r < first.waterHeight))
                            continue;
                        if (r + point.worldCentre.y > first.waterHeight)
                        {
                            const float depth = first.waterHeight - (point.worldCentre.y - r);
                            const float rest = r * 2.0f - depth;
                            point.underwaterVolume = (depth * r * 3.0f - depth * depth) * depth * kThirdPi;
                            const float shift = -(rest * rest * 3.0f / ((r * 3.0f - depth) * 4.0f));
                            point.underwaterCentre = MulAdd(first.waterPlane, shift, point.underwaterCentre);
                        }
                        else
                        {
                            point.underwaterVolume = point.volumeFraction * entry->volume;
                        }
                        if (point.underwaterVolume > 0.0f)
                        {
                            if (first.underwaterVolume == 0.0f)
                            {
                                first.underwaterCentre = point.underwaterCentre;
                                first.underwaterVolume = point.underwaterVolume;
                            }
                            else
                            {
                                const float total = point.underwaterVolume + first.underwaterVolume;
                                first.underwaterCentre = Scale(first.underwaterCentre, 1.0f / total * first.underwaterVolume);
                                first.underwaterCentre = MulAdd(point.underwaterCentre, 1.0f / total * point.underwaterVolume, first.underwaterCentre);
                                first.underwaterVolume = total;
                            }
                        }
                    }
                }
            }
            else
            {
                first.underwaterVolume = entry->volume;
            }
        }
        else
        {
            first.underwaterVolume = 0.0f;
        }

        if (first.underwaterVolume > 0.0f)
        {
            entry->waterFlags |= 1;
            if (first.underwaterVolume < entry->volume)
                entry->waterFlags |= 2;
            probe->underwaterVolume += first.underwaterVolume;
            probe->weightedUnderwaterVolume = entry->underwaterWeight * first.underwaterVolume + probe->weightedUnderwaterVolume;
            if (useEntryCentre)
                first.underwaterCentre = entry->worldCentre;
        }
    }
}

// 0x8234BA90. Each entry partly under water gets an impulse against gravity at the centre of that part.
void RigidBodyProbe_AddBuoyancyImpulses(InlineArray* entries, InlineArray* out, const Vec4* gravity)
{
    constexpr uint32_t kFlags = 4;
    RigidBodyProbeEntry* const end = InlineArray_End<RigidBodyProbeEntry>(*entries);
    for (RigidBodyProbeEntry* entry = InlineArray_Begin<RigidBodyProbeEntry>(*entries); entry < end; ++entry)
    {
        ProbeSphere& first = entry->spheres[0];
        if (first.underwaterVolume > 0.0f)
        {
            const Vec4 impulse = Scale(*gravity, -(first.waterDensity * first.underwaterVolume));
            ProbeImpulse_AddToList(out, entry->id, &first.underwaterCentre, &impulse, kFlags);
        }
    }
}

// 0x8234B000. Moves each taken entry with an open face by the body, and asks for the water at its first point; each
// once a step.
void RigidBodyProbe_PlaceDraggedEntries(RigidBodyProbe* probe, void* body, const Matrix44* transform, InlineArray* entries)
{
    RigidBodyProbeEntry* const end = InlineArray_End<RigidBodyProbeEntry>(*entries);
    for (RigidBodyProbeEntry* entry = InlineArray_Begin<RigidBodyProbeEntry>(*entries); entry < end; ++entry)
    {
        if (!(entry->groupBit & probe->groupMask) || entry->openFaceCount <= 0)
            continue;
        uint16_t done = entry->doneFlags;
        if ((done & 0x87) == 0x87)
            continue;
        if (!(done & 1))
        {
            hkVector4_setTransformedPos(&entry->worldPosition, transform, &entry->position);
            done |= 1;
        }
        if (!(done & 4))
        {
            const Vec4 centre = Add(entry->pointsCentre, entry->position);
            hkVector4_setTransformedPos(&entry->worldCentre, transform, &centre);
            done |= 4;
        }
        if (!(done & 2))
        {
            for (int32_t i = 0; i < static_cast<int8_t>(entry->pointCount); ++i)
            {
                const Vec4 point = Add(entry->turnedPoints[i], entry->position);
                hkVector4_setTransformedPos(&entry->worldPoints[i], transform, &point);
            }
            done |= 2;
        }
        if (!(done & 0x80))
        {
            const uint8_t flags = static_cast<uint8_t>(entry->flags ^ 2);
            ProbeSphere& first = entry->spheres[0];
            if (flags & 7)
                probe->waterCallback(probe->ownerWorld, body, &first.worldCentre, &first.waterHeight, &first.waterDensity, &first.waterPlane,
                             &first.waterPush);
            done |= 0x80;
            entry->flags = flags;
        }
        entry->doneFlags = done;
    }
}

namespace
{
// 0x8234BF00. Where the plane crosses from a to b, kept on the segment.
void Plane_GetSegmentCrossing(const Vec4* plane, const Vec4* a, const Vec4* b, Vec4* out)
{
    const float distanceA = Dot3(*plane, *a) + plane->w;
    const float distanceB = Dot3(*plane, *b) + plane->w;
    float t = std::fabs(distanceA) / (std::fabs(distanceB) + std::fabs(distanceA));
    if (t < 0.0f)
        t = 0.0f;
    else if (t > 1.0f)
        t = 1.0f;
    *out = MulAdd(Sub(*b, *a), t, *a);
}

// 0x8234BF90. The share of the triangle a, b, c on the plane's negative side.
float Triangle_GetShareBelowPlane(const Vec4* plane, const Vec4* a, const Vec4* b, const Vec4* c)
{
    const Vec4 points[3] = {*a, *b, *c};
    int32_t below = 0;
    int32_t lastBelow = 0;
    int32_t lastAbove = 0;
    for (int32_t i = 0; i < 3; ++i)
    {
        if (Dot3(*plane, points[i]) + plane->w >= 0.0f)
        {
            lastAbove = i;
        }
        else
        {
            lastBelow = i;
            ++below;
        }
    }
    if (below == 0)
        return 0.0f;
    if (below != 1 && below != 2)
        return 1.0f;

    const float area = Length3(Cross(Sub(points[1], points[0]), Sub(points[2], points[0]))) * 0.5f;
    // The corner alone on its side, and the triangle it makes with where its two edges cross.
    const int32_t lone = below == 1 ? lastBelow : lastAbove;
    const int32_t prev = lone == 0 ? 2 : lone - 1;
    const int32_t next = lone == 2 ? 0 : lone + 1;
    Vec4 edge1;
    Vec4 edge2;
    Plane_GetSegmentCrossing(plane, &points[lone], &points[prev], &edge1);
    Plane_GetSegmentCrossing(plane, &points[lone], &points[next], &edge2);
    const float part = Length3(Cross(Sub(edge1, points[lone]), Sub(edge2, points[lone])));
    if (below == 1)
        return part / area * 0.5f;
    return (area - part * 0.5f) / area;
}
} // namespace

// 0x8234B198. Each open face of a taken entry moving faster than 0.3 along its normal, against the water's push under
// water or a pusher's above it, becomes a contact with its area above and under the water.
void RigidBodyProbe_CollectDragContacts(RigidBodyProbe* probe, void* body, const Matrix44* transform, InlineArray* entries,
                        InlineArray* out)
{
    constexpr float kMinSpeed = 0.3f;     // flt_821003F8
    constexpr float kThird = 0.33333334f; // dbl_821097E0 + 0xE4
    constexpr float kQuarter = 0.25f;     // unk_82108A9C + 0x10
    RigidBodyProbe_PlaceDraggedEntries(probe, body, transform, entries);
    GameWorld* const world = probe->ownerWorld;
    const bool pushed = LevelPushers_HasBodyInside(world->level, body) != 0;
    Vec4 push = kZero; // v77
    float value = 0.0f;
    const Vec4 centreOfMass = HavokEntity_CenterOfMass(body);
    probe->airCallback(world, body, &centreOfMass, 0.0f, &value, nullptr);

    RigidBodyProbeEntry* const end = InlineArray_End<RigidBodyProbeEntry>(*entries);
    for (RigidBodyProbeEntry* entry = InlineArray_Begin<RigidBodyProbeEntry>(*entries); entry < end; ++entry)
    {
        if (!(entry->groupBit & probe->groupMask) || entry->openFaceCount <= 0)
            continue;
        const ProbeSphere& first = entry->spheres[0];
        uint16_t found = static_cast<uint16_t>(entry->waterFlags | 8);
        uint8_t& seen = probe->waterFlagsById[static_cast<uint8_t>(entry->id)];
        const uint8_t before = seen;
        for (int32_t i = 0; i < entry->faceCount; ++i)
        {
            const ProbeFace& face = entry->faces[i];
            if (!(face.flags & 0x80))
                continue;
            const Vec4& p0 = entry->worldPoints[static_cast<int8_t>(face.pointIndices[0])];
            const Vec4& p1 = entry->worldPoints[static_cast<int8_t>(face.pointIndices[1])];
            const Vec4& p2 = entry->worldPoints[static_cast<int8_t>(face.pointIndices[2])];
            const Vec4& p3 = entry->worldPoints[static_cast<int8_t>(face.pointIndices[3])];
            Vec4 normal;
            hkVector4_setRotatedDir(&normal, transform, &face.normal);
            Vec4 centre;
            Vec4 low;
            Vec4 high;
            if (face.pointCount == 3)
            {
                centre = Scale(Add(p0, Add(p1, p2)), kThird);
                low = Min(p0, Min(p1, p2));
                high = Max(p0, Max(p1, p2));
            }
            else
            {
                centre = Scale(Add(Add(p0, p1), Add(p2, p3)), kQuarter);
                low = Min(Min(p0, p1), Min(p2, p3));
                high = Max(Max(p0, p1), Max(p2, p3));
            }
            const Vec4 velocity = Add(Cross(HavokRigidBody_AngularVelocity(body), Sub(centre, centreOfMass)),
                                      HavokRigidBody_LinearVelocity(body));

            ProbeContact* contact = nullptr;
            float speed = 0.0f;
            float under = 0.0f;
            bool wet = true;
            if (high.y <= first.waterHeight)
            {
                const Vec4 relative = probe->ignoresWaterPush ? velocity : Sub(velocity, first.waterPush);
                speed = Dot3(relative, normal);
                if (speed <= kMinSpeed)
                    continue;
                contact = static_cast<ProbeContact*>(InlineArray_Push(out));
                if (!contact)
                    continue;
                contact->dryArea = 0.0f;
                under = face.area;
            }
            else if (low.y >= first.waterHeight)
            {
                if (pushed)
                    probe->airCallback(probe->ownerWorld, body, &centre, 0.0f, &value, &push);
                const Vec4 relative = pushed ? Sub(velocity, push) : velocity;
                speed = Dot3(relative, normal);
                if (speed <= kMinSpeed)
                    continue;
                contact = static_cast<ProbeContact*>(InlineArray_Push(out));
                if (!contact)
                    continue;
                contact->dryArea = face.area;
                contact->airDensity = value;
                contact->airSpeed = speed;
                contact->airLiftDivisor = face.airLift.w;
                contact->wetArea = 0.0f;
                wet = false;
            }
            else
            {
                const Vec4 relative = probe->ignoresWaterPush ? velocity : Sub(velocity, first.waterPush);
                speed = Dot3(relative, normal);
                if (speed <= kMinSpeed)
                    continue;
                contact = static_cast<ProbeContact*>(InlineArray_Push(out));
                if (!contact)
                    continue;
                const float area = face.area;
                if (face.pointCount == 3)
                {
                    under = Triangle_GetShareBelowPlane(&first.waterPlane, &p0, &p1, &p2) * area;
                }
                else
                {
                    const float a = Triangle_GetShareBelowPlane(&first.waterPlane, &p2, &p3, &p0);
                    const float b = Triangle_GetShareBelowPlane(&first.waterPlane, &p0, &p1, &p2);
                    under = (a + b) * (area * 0.5f);
                }
                contact->dryArea = area - under;
                contact->airDensity = value;
                contact->airSpeed = speed;
                contact->airLiftDivisor = face.airLift.w;
            }
            if (wet)
            {
                contact->wetArea = under;
                contact->waterDensity = first.waterDensity;
                contact->waterSpeed = speed;
                contact->waterLiftDivisor = face.waterLift.w;
            }

            contact->id = static_cast<uint16_t>(entry->id) | (static_cast<uint32_t>(i) << 16);
            contact->dragCoefficient = face.dragCoefficient;
            contact->centre = centre;
            contact->normal = normal;
            if (contact->dryArea > 0.0f && contact->airLiftDivisor != 0.0f)
                hkVector4_setRotatedDir(&contact->airLift, transform, &face.airLift);
            if (contact->wetArea > 0.0f && contact->waterLiftDivisor != 0.0f)
                hkVector4_setRotatedDir(&contact->waterLift, transform, &face.waterLift);
            found |= 4;
        }
        entry->waterFlags = found;
        seen = static_cast<uint8_t>(found | before);
    }
}

// 0x8234BB28. The drag: out gets each contact's push along its normal, out2 its pull along the face's airLift
// and normal, both by its speed squared.
void RigidBodyProbe_AddDragAndLiftImpulses(RigidBodyProbe* probe, InlineArray* in, InlineArray* out, InlineArray* out2)
{
    constexpr float kMinPull = 0.1f; // flt_820FF3BC
    ProbeContact* const begin = InlineArray_Begin<ProbeContact>(*in);
    ProbeContact* const end = InlineArray_End<ProbeContact>(*in);
    if (g_probeDragEnabled && (probe->isEnabled || g_probeDragForced))
    {
        for (const ProbeContact* contact = begin; contact < end; ++contact)
        {
            float force = 0.0f;
            if (contact->dryArea > 0.0f)
                force = std::fabs(contact->airSpeed) * contact->airDensity * contact->dragCoefficient * contact->airSpeed * g_probeDragScale *
                        contact->dryArea * -0.5f;
            if (contact->wetArea > 0.0f)
                force = -(std::fabs(contact->waterSpeed) * contact->waterDensity * contact->dragCoefficient * contact->waterSpeed *
                              g_probeDragScale * contact->wetArea * 0.5f -
                          force);
            if (force == 0.0f)
                continue;
            auto* const impulse = static_cast<ProbeImpulse*>(InlineArray_Push(out));
            if (!impulse)
                continue;
            impulse->id = static_cast<int32_t>(contact->id);
            impulse->flags = 0;
            impulse->length = std::fabs(force);
            impulse->point = contact->centre;
            impulse->impulse = Scale(contact->normal, force);
        }
    }
    if (g_probeLiftEnabled && (probe->isEnabled || g_probeLiftForced))
    {
        for (const ProbeContact* contact = begin; contact < end; ++contact)
        {
            if (contact->airLiftDivisor == 0.0f && contact->waterLiftDivisor == 0.0f)
                continue;
            Vec4 pull = kZero; // v77
            bool any = false;
            if (contact->dryArea > 0.0f && contact->airLiftDivisor != 0.0f)
            {
                const float scale = std::fabs(contact->airSpeed) * contact->airDensity * contact->airSpeed * contact->dryArea *
                                    0.5f / contact->airLiftDivisor;
                if (std::fabs(scale) > kMinPull)
                {
                    const Vec4 direction{contact->airLift.x, contact->airLift.y, contact->airLift.z, 0.0f}; // w from v77
                    pull = MulAdd(direction, scale, pull);
                    any = true;
                }
            }
            if (contact->wetArea > 0.0f && contact->waterLiftDivisor != 0.0f)
            {
                const float scale = std::fabs(contact->waterSpeed) * contact->waterDensity * contact->waterSpeed * contact->wetArea *
                                    0.5f / contact->waterLiftDivisor;
                if (std::fabs(scale) > kMinPull)
                {
                    const Vec4 direction{contact->waterLift.x, contact->waterLift.y, contact->waterLift.z, 0.0f};
                    pull = MulAdd(direction, scale, pull);
                    any = true;
                }
            }
            if (!any)
                continue;
            auto* const impulse = static_cast<ProbeImpulse*>(InlineArray_Push(out2));
            if (!impulse)
                continue;
            impulse->id = static_cast<int32_t>(contact->id);
            impulse->flags = 0;
            impulse->point = contact->centre;
            impulse->impulse = pull;
            impulse->length = Length3(pull);
        }
    }
}

// 0x8234C800. value falls off exponentially with the point's height.
void RigidBodyProbe_DefaultGetAir(GameWorld* world, void* body, const Vec4* point, float radius, float* value, Vec4* out)
{
    if (value)
        *value = g_airDensity * static_cast<float>(std::exp(static_cast<double>(-(point->y * g_airDensityFalloff))));
    if (out)
        LevelPushers_GetPushAtPoint(world->level, body, point, out, radius);
}

// 0x8234C890. The water height at a point, -1000000 with none; plane gets World_GetWaterAt's unk vector, its w
// the vector's dot with the point negated.
void RigidBodyProbe_DefaultGetWaterHeight(GameWorld* world, void*, const Vec4* point, float* height,
                                         float* density, Vec4* plane, Vec4* push)
{
    if (!height)
        return;
    Vec4 normal{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w}; // v72
    if (push)
    {
        if (!World_GetWaterAt(world, point, height, &normal, push, nullptr))
        {
            *push = kZero;
            *height = kNoWater;
        }
    }
    else if (!world->water || !LevelWater_GetHeight(world->water, &point->x, height, nullptr, 0))
    {
        *height = kNoWater;
    }
    if (density)
        *density = g_waterDensity;
    if (plane)
    {
        *plane = normal;
        plane->w = 0.0f - Dot3(normal, *point);
    }
}
