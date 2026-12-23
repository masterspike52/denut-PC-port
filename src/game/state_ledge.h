#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"

struct Array;
struct Entity;
struct EntityAC8;
struct WorldQuery; // 0x8223A330

// An edge an entity may hang from, 80 bytes; its ledgeEdges holds them and rejectedEdges the ones ruled out, which
// only have body, start and end set.
struct LedgeEdge
{
    void* body;        // 0x00, the body it's on
    Vec4 nearestPoint; // 0x10, its point nearest the entity
    Vec4 start;        // 0x20, its start
    Vec4 end;          // 0x30, and end
    Vec4 normal;       // 0x40, the normal of its side; of a convex shape's own edges, of the face
};

// Finds a ledge in front of an entity that jumps: the body it's on, and in that body's space the place on its edge, its
// normal and which way it runs.
bool Common_util_helper_8253E720(Entity* entity, void** ledge, Vec4* a, Vec4* b, Vec4* c); // 0x8253E720
// The same round the point without the checks; place and normal are in the world.
bool Common_util_helper_8253E960(Entity* entity, const Vec4& point, float radius, void** ledge, Vec4* place,
                                 Vec4* normal, Vec4* a, Vec4* b, Vec4* c); // 0x8253E960
// Whether a sphere gets from the point to the ledge with nothing in its way; if not, the point moves to where it stops.
bool Common_util_helper_8253ED18(Entity* entity, Vec4* point, float radius, const Vec4* place,
                                 const Vec4* normal); // 0x8253ED18
// The way from the point to the hits' nearest.
Vec4 Common_util_helper_8253EE28(const Array* hits, const Vec4& point); // 0x8253EE28
// Sorts the edges of what was hit into those that will do and those that won't.
void Common_util_helper_8253EED0(const Entity* entity, const Array* hits, const Vec4* point, const Vec4* direction,
                                 float radius, Array** edges, Array** rejected); // 0x8253EED0
// Adds a convex shape's edge when the sphere meets it; whether it did. All but transform are in the shape's space.
bool Common_util_helper_8253F4E0(void* body, const Matrix44* transform, const Vec4* point, float radius,
                                 const Vec4* start, const Vec4* end, const Vec4* plane,
                                 std::vector<LedgeEdge>* edges); // 0x8253F4E0
// Judges one edge, against the triangles hit or else the convex shape's own edges; rejected may be null.
void Common_util_helper_8253F690(const Array* hits, const std::vector<LedgeEdge>* shapeEdges, void* body,
                                 const Vec4* point, const Vec4* direction, const Vec4* start, const Vec4* end,
                                 Array** edges, Array** rejected); // 0x8253F690
void Common_util_helper_8253F970(Array* edges, const Array* rejected); // 0x8253F970, takes the ruled out ones off
// Whether the edge is one of an upright triangle's that faces the entity.
bool Common_util_helper_8253FA78(const Array* hits, const Vec4* direction, const Vec4* start,
                                 const Vec4* end); // 0x8253FA78
// Whether it's one of an upright face's that does.
bool Common_util_helper_8253FBF0(const std::vector<LedgeEdge>* shapeEdges, const Vec4* direction, const Vec4* start,
                                 const Vec4* end); // 0x8253FBF0
bool Common_util_helper_8253FCE8(Entity* entity, const EntityAC8* body, const Vec4& place,
                                 const Vec4& normal); // 0x8253FCE8, there's room to hang there
// All the query's hits in one array, for the caller to free.
Array* Common_util_helper_82394D20(const WorldQuery* entry); // 0x82394D20
