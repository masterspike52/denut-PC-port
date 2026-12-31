#pragma once

#include <cstdint>

#include "core/inline_array.h"
#include "core/jobs.h"
#include "core/math.h"
#include "game/entity.h"
#include "game/worlds.h"
#include "libraries/path_engine.h"

// How a mind walks over its world's PathEngine mesh: the queries the path job runs for it, and following the result.
// Mesh positions are in hundredths, z first, then x. The masks pick the setup's obstacle sets left out of a query, and
// the entities given with a count leave their agents out of it too.

// A point of a path 0x823A6B70 copies out, 32 bytes.
struct MindPathPoint
{
    Vec4 position; // 0x00
    int32_t link;  // 0x10, the NavigationLink it goes to the next one by, or -1
    uint8_t unk14[0xC];
};
static_assert(sizeof(MindPathPoint) == 0x20);

// Walks the mind's entity to the point: Done within arrive of it, Failed when there's no way. It slows down from slow
// on. step, stepOffMesh and stepReach say how its agent moves along the path, near and far when the path is too old.
int32_t entityMindHuman_WalkToPoint(ActorMind* mind, WorldPad* pad, const Vec4* point, float arrive, float slow,
                                      float speed, Entity* const* entities, int32_t count, uint32_t mask,
                                      int32_t boundNear, float step, float stepOffMesh, float stepReach, float near,
                                      float far, int32_t curve, int32_t noDirection, float curveLength, float curve1,
                                      float curve2); // 0x8224A3D0
int32_t MindNavigation_StepWalk(Entity* entity, PathEngineContext* context, const LevelShape* shape,
                                             Entity* const* entities, int32_t count, WorldPad* pad, const Vec4* point,
                                             float arrive, float slow, float speed, uint32_t mask, int32_t boundNear,
                                             float step, float stepOffMesh, float stepReach, float near, float far,
                                             int32_t curve, int32_t noDirection, float curveLength, float curve1,
                                             float curve2); // 0x82232A08
// Whether it's stuck beside the point: against a wall it walks into, and within its radius.
int32_t entityMindHuman_IsStuckByPoint(ActorMind* mind, const Vec4* point); // 0x8224B558
bool actorBody_IsMovingIntoWall(const ActorBody* body, float* out); // 0x823A4728, moving into the wall
bool actorBody_IsMovingAlongStick(const ActorBody* body, float* out); // 0x823A47D0, moving as its stick says

// The context an entity's queries go by.
PathEngineContext* MindNavigation_Context(const NavigationSetup* setup, const Entity* entity);

// A free position by the point (or the entity), looking horizontal and vertical metres for the mesh and distance for
// room. keep has a copy of the agent hold the place.
int32_t MindNavigation_FindFreePlace(Entity* entity, Navigation* navigation, const Vec4* point,
                                      PathEngineContext* context, float horizontal, float distance, float vertical,
                                      Entity* const* entities, int32_t count, uint32_t mask, int32_t keep,
                                      Vec4* out); // 0x823A6678
// A random one within the distance, in the box of the half sizes a and b, in the shape, or in it and near the point.
int32_t MindNavigation_PickRandomPlaceNear(Entity* entity, const Vec4* point, PathEngineContext* context, Vec4* out,
                                      float distance, uint32_t mask); // 0x823A6080
int32_t MindNavigation_PickRandomPlaceInBox(Entity* entity, const Vec4* point, const Vec4* a, const Vec4* b,
                                      PathEngineContext* context, Vec4* out, uint32_t mask); // 0x823A6218
int32_t MindNavigation_PickRandomPlaceInShape(Entity* entity, const LevelShape* shape, PathEngineContext* context,
                                              Vec4* out, uint32_t mask); // 0x823A63A8
int32_t MindNavigation_PickRandomPlaceInShapeNear(Entity* entity, const Vec4* point, const LevelShape* shape,
                                              PathEngineContext* context, Vec4* out, float radius,
                                              uint32_t mask); // 0x823A64C0
int32_t LevelShape_GetFlatBounds(const LevelShape* shape, Vec4* min, Vec4* max); // 0x82398DF8, its box

// Finds a path between the points for something other than walking: Done once it's there, else Running or Failed.
int32_t MindNavigation_FindPathBetween(Entity* entity, Navigation* navigation, const Vec4* from, const Vec4* to,
                                              PathEngineContext* context, Entity* const* entities, int32_t count,
                                              uint32_t mask); // 0x823A6890
// A path away from the other entity, which it looks for ahead seconds of its way on: the first asks the job and gives
// an ActorGoalResult, the second finds it at once. out gets where it ends.
int32_t MindNavigation_RequestFleePath(Entity* entity, const Entity* other, float distance, float ahead, uint32_t mask,
                                        Vec4* out); // 0x823A3638
int32_t MindNavigation_FindFleePathNow(Entity* entity, const Entity* other, float distance, float ahead,
                                        Vec4* out); // 0x823A3890
// Copies that path out as MindPathPoints, and makes a world 0x540 path of them.
int32_t MindNavigation_CopyPathPoints(const Entity* entity, const Navigation* navigation,
                                              InlineArray* list); // 0x823A6B70
void WorldPath_AddFoundPathPoints(WorldPath* path, const GameWorld* world,
                                           const InlineArray* list); // 0x825460D8

// The steps of walking.
Navigation** MindNavigation_ListEntityNavigations(Entity* const* entities, int32_t count); // 0x82271590, their navigations
PathEnginePosition PathEnginePath_GetLastPoint(void* path); // 0x821E7BC8, where it ends
// Whether the position is on the mesh and free, and its path was followed for less than most seconds, 0 for any.
bool NavigationHolder_IsPositionUsable(const NavigationHolder* holder, const NavigationSetup* setup,
                                   const PathEnginePosition* position, float most,
                                   PathEngineContext* context); // 0x821E7E60
bool NavigationHolder_CanGoToPosition(const NavigationHolder* holder, NavigationSetup* setup,
                                   const PathEnginePosition* position, PathEngineContext* context, uint32_t mask,
                                   Navigation* const* navigations, int32_t count); // 0x823AC480, can be gone to
void WorldNavigation_QueueQuery(WorldNavigation* job, PathQueryBase* item);     // 0x82263F30, queues a query
int32_t NavigationHolder_TakeQueryResult(NavigationHolder* holder, const PathQueryBase* item); // 0x82274BA8, its result
// The position nearest to it with room for the shape within the distance, in the mesh's units.
PathEnginePosition NavigationSetup_FindRoomNear(NavigationSetup* setup, PathEngineContext* context,
                                               const PathEnginePosition* position, PathEngineShape* shape,
                                               int32_t distance, Entity* const* entities, int32_t count,
                                               uint32_t mask); // 0x8236E730
int32_t NavigationHolder_ReservePlace(NavigationHolder* holder, const PathEnginePosition* position); // 0x8236EBD8
void NavigationHolder_GetQueryBounds(const NavigationHolder* holder, const PathEnginePosition* position,
                                   const LevelShape* shape, int32_t* bounds); // 0x8236ED70, a query's bounds
int32_t NavigationHolder_IsPathStillGood(const NavigationHolder* holder, const PathEnginePosition* at,
                                             const PathEnginePosition* goal, float distance, float near,
                                             float far); // 0x823A6C80, whether its path will still do
void WorldNavigation_RequestPath(WorldNavigation* job, Entity* entity, PathEngineContext* context,
                                          Entity* const* entities, int32_t count, const PathEnginePosition* goal,
                                          const LevelShape* shape, float seconds, uint32_t mask, int32_t boundNear,
                                          int32_t noBounds, int32_t curve, int32_t noDirection, float curveLength,
                                          float curve1, float curve2); // 0x823A6DF8, asks for a path
void WorldNavigation_RequestStep(WorldNavigation* job, Navigation* navigation, const NavigationHolder* holder,
                                          PathEngineContext* context, Entity* const* entities, int32_t count,
                                          uint32_t mask, float distance); // 0x823A7010, asks for a step along it
int32_t NavigationHolder_GetStepDistance(const NavigationHolder* holder, const PathEnginePosition* at,
                                             const PathEnginePosition* here, float step, float offMesh, float reach,
                                             float* out); // 0x823A70D0, how far that goes
// Points the stick from here to there, slower within slow of the goal.
void MindNavigation_PushStickTowards(int32_t hereZ, int32_t hereX, int32_t thereZ, int32_t thereX, float distance,
                                          float slow, float speed, WorldPad* pad); // 0x823A7200
void MindNavigation_DropPath(Entity* entity); // 0x823A7328, drops its path and its queries
