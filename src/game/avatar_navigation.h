#pragma once

#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"

struct Entity;
struct MovingPart;
struct Navigation;
struct PathEnginePosition; // 0x82204F20
struct GameWorld;
struct NavigationHolder;
struct WorldNavigation;
struct NavigationSetup;
class PathEngineObstacleSet;
class PathEngineShape;

// An entity's place in its world's PathEngine navigation. Its units are hundredths, with z first, then x.

void Navigation_Free(Navigation* navigation);                               // 0x823975A8, frees it
void WorldNavigation_ForgetNavigation(WorldNavigation* job, const Navigation* navigation); // 0x82396528, off its item lists
void NavigationHolder_Free(NavigationHolder* holder);   // 0x8236EA90, frees it
void NavigationHolder_ReleaseReservation(NavigationHolder* holder); // 0x8236EC98
// Whether it has an agent; without one, an actor's is made once its timer runs out.
int32_t Navigation_EnsureAgent(GameWorld* world, Navigation* navigation); // 0x82226608
void Navigation_PlaceAgent(GameWorld* world, Navigation* navigation, int32_t centreZ, int32_t centreX,
                          PathEngineShape* shape, PathEngineObstacleSet* set, const Vec4& position); // 0x821B5998
// Places an agent of the shape there, and in the set when given; false off the mesh.
int32_t NavigationHolder_CreateAgent(NavigationHolder* holder, PathEngineObstacleSet* set, PathEngineShape* shape,
                             const PathEnginePosition* position); // 0x821D6BE8
int32_t NavigationHolder_ReplaceAgent(NavigationHolder* holder, PathEngineShape* shape,
                               const PathEnginePosition* position); // 0x821D6B28, replaces its agent
int32_t NavigationHolder_MoveAgent(NavigationHolder* holder,
                                      const PathEnginePosition* position); // 0x8236ED08, moves its agent
// Whether its agent is at least the square root of its walk's stepReachSquared from there.
bool NavigationHolder_IsAgentBeyondReach(NavigationHolder* holder, const PathEnginePosition* position); // 0x8224A328

// A new shape of the entity: its model's own, or its box from above.
PathEngineShape* avatar_NewPathShape(Entity* entity, int32_t* centreZ, int32_t* centreX); // 0x821DEF10
PathEngineShape* PathEngineShape_NewFromCorners(const Vec4* corners, int32_t* centreZ,
                                     int32_t* centreX); // 0x82202930, the hull of eight points
int32_t ConvexHull_FromPoints(InlineArray* points, InlineArray* hull); // 0x8236F068, false with under 3 points
bool ConvexHull_IsEdge(const InlineArray* points, const Vec4* anchor, const Vec4* candidate,
                                 int32_t forward); // 0x8236F250
int Compare_Vec2XY(const void* a, const void* b); // 0x8236F3B0

// The mesh position at the point, in its units; the second looks up to the distances around it.
PathEnginePosition NavigationSetup_FindPosition(const NavigationSetup* setup, const Vec4& point); // 0x8236E4F0
PathEnginePosition NavigationSetup_FindPositionNear(const NavigationSetup* setup, int32_t horizontal, int32_t vertical,
                                             const Vec4& point); // 0x8236E400
PathEnginePosition NavigationSetup_FindWorldPosition(const NavigationSetup* setup,
                                             const Vec4& position); // 0x8236E580, from a world position

// As the entity joins the world: an agent for what moves, one placed in the mesh's fifth context for what can't, or
// its navigation goes when it's too small.
void avatar_JoinNavigation(Entity* entity, GameWorld* world); // 0x822BA188
void avatar_PlaceStaticObstacle(Entity* entity, GameWorld* world); // 0x822B9ED8, places it
// Places an agent for each of its model's own shapes there; false when it has none.
int32_t avatar_PlaceModelPathShapes(Entity* entity, const NavigationSetup* setup,
                                             const PathEnginePosition* position); // 0x822BA020

void avatar_StepNavigation(Entity* entity, int32_t keepsPath); // 0x8221AA80, steps it
void avatar_MoveNavigationAgent(Entity* entity);             // 0x822BA350, brings its agent to where it is
void avatar_DropPathIfStrayed(Entity* entity);             // 0x822BA5F0, drops its path once it has strayed
void MovingPart_MoveNavigationAgent(MovingPart* part);           // 0x8221C8F8, the same for a body's
// The corners of the body's box about its middle, turned as it is; false without a body.
int32_t MovingPart_GetBoxCorners(const MovingPart* part, Vec4* corners, Vec4* middle); // 0x8234A438
void Box_GetTurnedCorners(const Vec4& centre, const Vec4& half, const Matrix44& matrix,
                                 Vec4* out); // 0x8234A748, a box's eight corners
