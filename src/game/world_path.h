#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/worlds.h"

struct LevelElementLists;

// A world 0x540 path's point, vtable 0x82110F88, 192 bytes on the Xbox: one per type 22 level element, in points.
class WorldPathPoint : public WorldPathPart
{
public:
    void Destroy(int32_t flags) override; // 0x822D0A10

    Vec4 position{};         // 0x10, the element's position
    Vec4 innerPoint{};       // 0x20, position moved along sideDirection by the element's innerOffset
    Vec4 outerPoint{};       // 0x30, likewise by its outerOffset
    Vec4 sideDirection{};    // 0x40, the direction from position to frontEdge
    Vec4 backEdge{};         // 0x50, position moved back along the element's facing by its halfWidth
    Vec4 frontEdge{};        // 0x60, moved forward by the same
    Vec4 direction{};        // 0x70, the direction from the previous point to the next
    Vec4 reverseDirection{}; // 0x80, direction negated
    float planeDistance = 0; // 0x90, position along direction
    float halfWidth = 0;     // 0x98, the element's
    float halfHeight = 0;    // 0x9C, likewise
    float speedLimit = 0;    // 0xA0, likewise
    float angles[3]{};       // 0xA4, its angles with x negated and a half turn added to y
    int32_t usesAngles = 0;  // 0xB0, the element's
    uint32_t type = 0; // 0xB4, its pathPointType: 0, 1 or 2 picks the class of the segment that leads here
};

// A world 0x540 path's segment between two points, base vtable 0x82110F8C, in the path's segments.
class WorldPathSegment : public WorldPathPart
{
public:
    void Destroy(int32_t flags) override; // 0x822D0EE0
    virtual void BuildPlanes() = 0;
    virtual float GetFractionAt(const Vec4& position) const; // 0x822D1300
    virtual bool ContainsPoint(const Vec4& position, float margin) const = 0;
    virtual float GetHeightAt(float t) const = 0;
    virtual float GetDistanceBetween(const Vec4& a, const Vec4& b) const = 0;

    WorldPathPoint* startPoint = nullptr; // 0x10, its first point
    WorldPathPoint* endPoint = nullptr;   // 0x14, its second
    WorldPathSegment* next = nullptr;     // 0x18, the next, or null
    WorldPathSegment* previous = nullptr; // 0x1C, the previous, or null
    Vec4 direction{};                     // 0x20, the direction from its first point's innerPoint to its second's
    Vec4 sideNormal{};                    // 0x30, a side plane's normal; sideDistance is its distance
    Vec4 otherSideNormal{};               // 0x40, the other side's, with otherSideDistance
    float sideDistance = 0;               // 0x50
    float otherSideDistance = 0;          // 0x54
    float length = 0;                     // 0x58, the distance between its points
    float innerLength = 0;                // 0x5C, the spline length through the points' innerPoint
    float outerLength = 0;                // 0x60, through their outerPoint
    float startDistance = 0;              // 0x64, the length of the segments before it
    float yaw = 0;                        // 0x68, the yaw halfway between the previous segment's and its own
    int32_t kind = 0;                     // 0x6C, 0, 3 or 6 by class
};

// vtable 0x820015F4, 112 bytes on the Xbox: a segment to a point of type 0.
class WorldPathGroundSegment : public WorldPathSegment
{
public:
    void BuildPlanes() override;                                       // 0x822D11F0
    bool ContainsPoint(const Vec4& position, float margin) const override; // 0x822D1358
    float GetHeightAt(float t) const override;                         // 0x8223DA98
    float GetDistanceBetween(const Vec4& a, const Vec4& b) const override;    // 0x821E41C8, Vector3_DistanceXZ
};

// vtable 0x82110FBC, 112 bytes on the Xbox: a segment to a point of type 1.
class WorldPathPointHeightSegment : public WorldPathGroundSegment
{
public:
    float GetHeightAt(float t) const override; // 0x822D1420
};

// vtable 0x82110FA4, 160 bytes on the Xbox: a segment to a point of type 2, with floor and ceiling planes.
class WorldPathFlyingSegment : public WorldPathSegment
{
public:
    void BuildPlanes() override;                                       // 0x822D0F28
    bool ContainsPoint(const Vec4& position, float margin) const override; // 0x82235DC8
    float GetHeightAt(float t) const override;                         // 0x822D1420
    float GetDistanceBetween(const Vec4& a, const Vec4& b) const override;    // 0x822D11A8

    Vec4 floorNormal{};        // 0x70, the floor plane's normal; floorDistance is its distance
    Vec4 ceilingNormal{};      // 0x80, the ceiling's, with ceilingDistance
    float floorDistance = 0;   // 0x90
    float ceilingDistance = 0; // 0x94
};

WorldPath* WorldPath_Create(GameWorld* world);        // 0x822CFF10
void WorldPath_BuildSegments(WorldPath* path); // 0x822D0110
void WorldPath_MeasureSegments(WorldPath* path); // 0x822D01F0
void WorldPath_AddSegment(WorldPath* path, WorldPathPoint* from,
                                          WorldPathPoint* to);        // 0x822D0940
void WorldPathSegment_MeasureSplineLengths(WorldPathSegment* segment); // 0x822D0B90
bool WorldPath_AddCheckpointPoints(WorldPath* path, GameWorld* world, uint32_t mask,
                                uint16_t start);                              // 0x82545CE0
bool LevelElements_IsPathStartCheckpoint(const LevelElementLists* lists, uint16_t id); // 0x82549610
void World_CreateCheckpointPaths(GameWorld* world, uint32_t groups);                  // 0x82384DB8

// The path's world step: each entity's block follows it and keeps a point ahead of it to steer for.
struct WorldPathFollower;
void WorldPath_Step(WorldPath* path); // 0x822CFC98
void WorldPath_StepFollowers(WorldPath* path); // 0x822D06F8
// The point the distance ahead of point along the segments from segment, blended across the path; smooth follows
// the spline. outSegment, if set, takes the segment it is on.
void SplinePath_GetPointAtDistance(WorldPathSegment* segment, int32_t smooth, Vec4* out, WorldPathSegment** outSegment,
                                   float distance, float blend, const Vec4& point); // 0x821E3F30
void WorldPathFollower_UpdateProgress(WorldPath* path, WorldPathFollower* block,
                                     const Vec4& position); // 0x82235F88
void WorldPathFollower_CountLap(WorldPathFollower* block, WorldPath* path,
                                     const Vec4& position); // 0x821D8730
int32_t WorldPath_UpdateCurrentSegment(WorldPath* path, WorldPathSegment** segment, int32_t widen,
                                        const Vec4& position); // 0x822D0820
WorldPathSegment* WorldPath_FindSegmentNear(const WorldPath* path, WorldPathSegment* segment, int32_t steps,
                                   const Vec4& position); // 0x822D05E8
float WorldPathFollower_GetLevelPathBlend(const WorldPath* path, const WorldPathFollower* block); // 0x822CFDB0
void WorldPathFollower_AdvanceAimPoint(WorldPath* path, WorldPathFollower* block, float distance, float lead,
                                     const Vec4& position); // 0x821E41F0
void WorldPathFollower_KeepAimPointAhead(const WorldPath* path, WorldPathFollower* block,
                                     const Vec4& position); // 0x821E40F8
void WorldPathFollower_PlaceAimPointAhead(WorldPathFollower* block, float distance, const Vec4& position); // 0x82273708
