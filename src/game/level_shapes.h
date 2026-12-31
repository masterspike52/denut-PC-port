#pragma once

#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"

struct LevelShapes;

constexpr uint16_t kLevelShapeCylinder = 0; // a sphere when extents[0] is zero
constexpr uint16_t kLevelShapeBox = 1;
constexpr uint16_t kLevelShapePolygon = 2;
constexpr uint32_t kLevelShapeFlagXZ = 0x80; // tests ignore the height

// A corner of a polygon shape, 20 bytes on the Xbox; edgeSlope and edgeIntercept give the edge to the next corner.
struct LevelShapeVertex
{
    float x;             // 0x00
    float y;             // 0x04
    float z;             // 0x08, z
    float edgeSlope;     // 0x0C, the edge's slope; the edge is skipped when it is zero
    float edgeIntercept; // 0x10, its intercept
};

// A trigger shape of a level, 0x50 bytes on the Xbox.
struct LevelShape
{
    uint16_t type;      // kLevelShapeCylinder, Box or Polygon
    uint16_t id;        // 0x02, the id LevelShapes_FindByIdContainingPoint matches
    uint32_t flags;     // 0x04
    uint16_t elementId; // 0x08, the id ScriptCondition_TestEntityInElementShape matches
    uint8_t unk0A[2];
    LevelShapes* owner; // 0x0C, the list it's in
    uint16_t amount;    // 0x10
    uint8_t unk12[2];
    int32_t objectType;         // 0x14, an object type, 0 for types 0 and 1
    int32_t unk18;              // 0x18
    uint8_t cameraMode;         // 0x1C
    uint8_t cameraDistanceKind; // 0x1D
    uint8_t unk1E;              // 0x1E
    uint8_t unk1F;              // 0x1F
    Vec4 center; // 0x20, the centre; the bottom centre of a cylinder
    union
    {
        float extents[4]; // 0x30: a cylinder's height, unused, its radius at 0x38; a box's half sizes, its yaw at 0x3C
        InlineArray polygon; // 0x30, a polygon's corners as LevelShapeVertex; 0x14 bytes on the Xbox
    };
    float unk40;
    float lowestY;        // 0x44, a polygon's height range
    float highestY;       // 0x48
    float boundingRadius; // 0x4C, a polygon's bounding radius
};

// 0xA78 in a world, 0x30 bytes on the Xbox.
struct LevelShapes
{
    struct GameWorld* world; // 0x00, the world
    union
    {
        InlineArray shapes; // 0x04, the shapes
        struct
        {
            LevelShape* begin;
            LevelShape* end;
        };
    };
    InlineArray secondShapes; // 0x18, the shapes added with flag 0x100
    uint32_t allFlags;        // 0x2C, every added shape's flags OR'd together
};

LevelShape* LevelShapes_Add(LevelShapes* shapes, uint16_t type, uint16_t id, uint32_t flags, uint16_t elementId,
                            uint8_t cameraMode, uint8_t cameraDistanceKind, uint8_t unk1E, uint8_t unk1F, int32_t objectType,
                            int32_t unk18, uint16_t amount); // 0x823991A0
struct Array;
// Adds a polygon shape over the points (Vec4s, in order), the height above them; unk3 isn't read.
void LevelShapes_AddPolygon(LevelShapes* shapes, uint8_t id, uint32_t flags, uint16_t elementId, Array* points,
                              uint8_t unk3, uint8_t cameraMode, uint8_t cameraDistanceKind, float height, uint8_t unk1E, uint8_t unk1F,
                              int32_t objectType, int32_t unk18, uint16_t amount); // 0x82397CD0

void Math_SinCos(float angle, float* sinOut, float* cosOut); // 0x8221C240
float Math_PolynomialSin(float angle);                         // 0x8221C130
float Math_PolynomialCos(float angle);                         // 0x8221C298
Vec4 Vector3_RotateByEuler(const float* angles, const Vec4& v); // 0x8221BFA0
Vec4 Vector3_RotateAboutY(const Vec4& v, float angle);           // 0x82201138, turns v about the y axis
Vec4 Vector3_MoveAlongYaw(const Vec4& v, float angle, float distance); // 0x82208AE8
void LevelShape_GetHalfSizes(const LevelShape* shape, Vec4* out); // 0x82398EA8, the shape's half sizes
int32_t LevelShape_GetAabb(const LevelShape* shape, Vec4* min, Vec4* max); // 0x82398C50, 0 for a type past the polygon
int32_t LevelShape_ContainsPoint(const Vec4* point, const LevelShape* shape);  // 0x82398A58
int32_t LevelShape_ContainsPointXZ(const LevelShape* shape, const Vec4* point); // 0x82399058
int32_t LevelShape_RandomPointInside(const LevelShapes* shapes, const LevelShape* shape,
                                     Vec4* out); // 0x823987B8, 0 when it found none
LevelShape* LevelShapes_FindByIdContainingPoint(const LevelShapes* shapes, const Vec4* point, int32_t id,
                                                bool xzOnly); // 0x82398AC8
void LevelShapes_CollectContainingPoint(const LevelShapes* shapes, const Vec4* point, int32_t id,
                                        InlineArray* out); // 0x82398B90
// The first shape with any of the flags that holds the point, else the nearest of them, or null.
LevelShape* LevelShapes_FindContainingOrNearest(const LevelShapes* shapes, const Vec4* point,
                                                uint32_t flags); // 0x82397F88
LevelShape* LevelShapes_FindByFlagsContainingPoint(const LevelShapes* shapes, const Vec4* point, uint32_t flags,
                                 int32_t objectType); // 0x82206B70
// The flag 0x100 shape the extent fits and the point falls in, else the nearest: its centre, yaw and 0x40000 flag.
int32_t LevelShapes_FindPlaceThatFits(const LevelShapes* shapes, const Vec4* point, const Vec4* extent,
                                         Vec4* position, Vec4* rotation, int32_t* flag); // 0x82398070
int32_t LevelShape_CylinderContainsPoint(const LevelShape* shape, const Vec4* point, float* distance); // 0x8222FAE8
int32_t LevelShape_BoxContainsPoint(const LevelShape* shape, const Vec4* point, float* distance); // 0x823992F0
int32_t LevelShape_BoxContainsPointXZ(const LevelShape* shape, const Vec4* point);              // 0x82399488
int32_t LevelShape_PolygonContainsPoint(const LevelShape* shape, const Vec4* point, bool checkRadius); // 0x82399548
int32_t LevelShape_PolygonContainsPointXZ(const LevelShape* shape, const Vec4* point,
                                          bool checkRadius); // 0x823995C8
int32_t LevelShape_PolygonEdgeCrossesRay(const LevelShapeVertex* a, const LevelShapeVertex* b, const Vec4& point,
                                         float length); // 0x823996C0
