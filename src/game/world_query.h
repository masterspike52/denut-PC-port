#pragma once

#include <cstdint>

#include "core/math.h"

class HavokAabbPhantom;
class HavokCdPointCollector;
struct Array;
struct HavokCollidable;
struct HavokLinearCastInput;
struct GameWorld;
struct WorldPhysics;
struct WorldQuery;
struct WorldQueryResult;
struct WorldQueryIgnored;
struct CastHit;

// Boxes given as two corners a and b: a point is inside when a <= p < b on each axis.
bool Aabb_ContainsPoint(const Vec4* a, const Vec4* b, const Vec4* point); // 0x821E00F0
bool Aabb_ClipSegmentSlab(float a, float b, float from, float to, float delta, float* tmin,
                          float* tmax);                                     // 0x82367F78
bool Aabb_IntersectsSegment(const Vec4* from, const Vec4* to, const Vec4* a, const Vec4* b); // 0x82368040

// Keeps the segment inside the world's bounds less margin; false when it lies outside them.
bool vehicleBlockJetEngine_util(GameWorld* world, const Vec4* from, Vec4* to, float margin,
                                int32_t clip); // 0x821E0150
Array** Array_ResetOrCreate(WorldQueryResult* result);           // 0x8224D6B0
CastHit* vehicleBlockJetEngine_util_82395098(WorldQuery* entry); // 0x82395098
void hkpGroupFilter_SetLayer16Collisions(WorldPhysics* block, uint32_t layers); // 0x821EFE80
uint32_t avatar_util_8221EF50(void* entity, int32_t key);                       // 0x8221EF50
Matrix44* Rope_util_8234AB60(Matrix44* out, void* body);                        // 0x8234AB60

// The world's ray and sphere casts. With noRecord clear the hit goes to a record of the entry's first result; to ends
// up at the hit, and stop makes the cast end at the first hit that passes.
int32_t Common_util_helper_82241AC0(GameWorld* world, const Vec4* from, Vec4* to, uint32_t mask,
                                    int32_t noRecord, int32_t stop, CastHit* hit,
                                    const WorldQueryIgnored* ignore, uint32_t layers); // 0x82241AC0
int32_t Common_util_82241C30(WorldQuery* entry, const Vec4* from, Vec4* to, uint32_t mask, int32_t noRecord,
                             int32_t stop); // 0x82241C30
// Everything the ray hits through layer 16, one result per entity; gives how many.
int32_t World_CastRayWithLayer(GameWorld* world, const Vec4* from, const Vec4* to, WorldQueryResult* results,
                               const WorldQueryIgnored* ignore, uint32_t layers); // 0x82345CD0
// Port-only: a ray against what overlaps the aabb phantom, through its filter info 2; the nearest surface of material
// flag 4 goes to hit.
bool World_PhantomRayHit(HavokAabbPhantom* phantom, const Vec4& from, const Vec4& to, CastHit* hit);
int32_t World_SphereCastWithLayer(GameWorld* world, const Vec4* from, Vec4* to, float radius, uint32_t mask,
                                  uint32_t exclude, int32_t noRecord, int32_t stop, CastHit* hit,
                                  const WorldQueryIgnored* ignore, uint32_t layers); // 0x82345DA8
// A sphere at the point overlapped with the world through layer 16, set to collide with layers. With stop it says
// whether anything passes; otherwise it fills results, one per entity, and gives how many.
int32_t World_SphereOverlapWithLayer(GameWorld* world, const Vec4* point, float radius, uint32_t mask,
                                     uint32_t exclude, int32_t stop, WorldQueryResult* results,
                                     const WorldQueryIgnored* ignore, uint32_t layers); // 0x823460C0
// Port-only: a linear cast into the collector; results gets what it touches at its start, one per entity. Gives how
// many.
int32_t World_LinearCastStarts(void* physics, const HavokCollidable* collidable, const HavokLinearCastInput* input,
                               HavokCdPointCollector* collector, WorldQueryResult* results,
                               const WorldQueryIgnored* ignore);
// Everything a 0.1 sphere touches from from to to through layer 16, one result per entity; gives how many.
int32_t entityAvatarProjectile_Slot6_helper_82345F80(GameWorld* world, const Vec4* from, const Vec4* to,
                                                     WorldQueryResult* results, const WorldQueryIgnored* ignore,
                                                     uint32_t layers); // 0x82345F80
// Likewise a sphere of radius, against the layers of 0xFFBDFFFF; 0 when an end isn't inside the physics world.
int32_t actor_Slot6_helper_82346230(GameWorld* world, const Vec4* from, const Vec4* to, uint32_t maxHits,
                                    WorldQueryResult* results, const WorldQueryIgnored* ignore,
                                    float radius); // 0x82346230
// A ray against what overlaps the phantom through layer 16; the nearest surface goes to hit and to ends up there.
int32_t vehicleBlockJetEngine_InitClass_callback_helper_823463F8(GameWorld* world, const Vec4* from, Vec4* to,
                                                                 CastHit* hit,
                                                                 const WorldQueryIgnored* ignore, uint32_t layers,
                                                                 HavokAabbPhantom* phantom); // 0x823463F8
// The overlap into the entry's results, for a point at least radius inside the world's bounds; 0 outside them.
int32_t WorldHook7_util_82241D38(WorldQuery* entry, const Vec4* point, float radius, uint32_t mask,
                                 uint32_t exclude, int32_t stop); // 0x82241D38
int32_t Common_util_82394E98(WorldQuery* entry, const Vec4* from, Vec4* to, float radius, uint32_t mask,
                             uint32_t exclude, int32_t noRecord, int32_t stop); // 0x82394E98
// The ray against what overlaps the phantom, into the entry's results.
int32_t vehicleBlockJetEngine_InitClass_callback_helper_82394FB8(WorldQuery* entry, const Vec4* from, Vec4* to,
                                                                 HavokAabbPhantom* phantom); // 0x82394FB8
// A ray kept inside the world's bounds, into the entry's results, one per entity; gives how many.
int32_t entityStrategyGruntbot_util(WorldQuery* entry, const Vec4* from, Vec4* to); // 0x82394DF0
Vec4 banjoactorBody_util_82264788(const CastHit* hit); // 0x82264788, the normal of what it hit
