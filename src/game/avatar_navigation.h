#pragma once

#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"

struct Entity;
struct Entity_758;
struct Entity_9B0;
struct PathEnginePosition; // 0x82204F20
struct GameWorld;
struct NavigationHolder;
struct WorldNavigation;
struct NavigationSetup;
class PathEngineObstacleSet;
class PathEngineShape;

// An entity's place in its world's PathEngine navigation. Its units are hundredths, with z first, then x.

void avatar_util_823975A8(Entity_9B0* navigation);                               // 0x823975A8, frees it
void avatar_util_helper_82396528(WorldNavigation* job, const Entity_9B0* navigation); // 0x82396528, off its item lists
void avatar_util_helper_8236EA90(NavigationHolder* holder);   // 0x8236EA90, frees it
void entityMindHuman_util_8236EC98(NavigationHolder* holder); // 0x8236EC98
// Whether it has an agent; without one, an actor's is made once its timer runs out.
int32_t avatar_shared_82226608(GameWorld* world, Entity_9B0* navigation); // 0x82226608
void Common_util_821B5998(GameWorld* world, Entity_9B0* navigation, int32_t centreZ, int32_t centreX,
                          PathEngineShape* shape, PathEngineObstacleSet* set, const Vec4& position); // 0x821B5998
// Places an agent of the shape there, and in the set when given; false off the mesh.
int32_t avatar_util_821D6BE8(NavigationHolder* holder, PathEngineObstacleSet* set, PathEngineShape* shape,
                             const PathEnginePosition* position); // 0x821D6BE8
int32_t avatar_shared_821D6B28(NavigationHolder* holder, PathEngineShape* shape,
                               const PathEnginePosition* position); // 0x821D6B28, replaces its agent
int32_t entityMindHuman_util_8236ED08(NavigationHolder* holder,
                                      const PathEnginePosition* position); // 0x8236ED08, moves its agent
// Whether its agent is at least the square root of its walk's stepReachSquared from there.
bool banjoactorStrategy_util_8224A328(NavigationHolder* holder, const PathEnginePosition* position); // 0x8224A328

// A new shape of the entity: its model's own, or its box from above.
PathEngineShape* avatar_util_821DEF10(Entity* entity, int32_t* centreZ, int32_t* centreX); // 0x821DEF10
PathEngineShape* avatar_util_82202930(const Vec4* corners, int32_t* centreZ,
                                     int32_t* centreX); // 0x82202930, the hull of eight points
int32_t avatar_util_helper_8236F068(InlineArray* points, InlineArray* hull); // 0x8236F068, false with under 3 points
bool avatar_util_helper_8236F250(const InlineArray* points, const Vec4* anchor, const Vec4* candidate,
                                 int32_t forward); // 0x8236F250
int Compare_Vec2XY(const void* a, const void* b); // 0x8236F3B0

// The mesh position at the point, in its units; the second looks up to the distances around it.
PathEnginePosition avatar_util_8236E4F0(const NavigationSetup* setup, const Vec4& point); // 0x8236E4F0
PathEnginePosition entityMindHuman_util_8236E400(const NavigationSetup* setup, int32_t horizontal, int32_t vertical,
                                             const Vec4& point); // 0x8236E400
PathEnginePosition entityMindHuman_util_8236E580(const NavigationSetup* setup,
                                             const Vec4& position); // 0x8236E580, from a world position

// As the entity joins the world: an agent for what moves, one placed in the mesh's fifth context for what can't, or
// its navigation goes when it's too small.
void avatar_HandleMessage_helper_822BA188(Entity* entity, GameWorld* world); // 0x822BA188
void avatar_HandleMessage_helper_822B9ED8(Entity* entity, GameWorld* world); // 0x822B9ED8, places it
// Places an agent for each of its model's own shapes there; false when it has none.
int32_t avatar_HandleMessage_helper_822BA020(Entity* entity, const NavigationSetup* setup,
                                             const PathEnginePosition* position); // 0x822BA020

void avatar_util_8221AA80(Entity* entity, int32_t keepsPath); // 0x8221AA80, steps it
void avatar_util_helper_822BA350(Entity* entity);             // 0x822BA350, brings its agent to where it is
void avatar_util_helper_822BA5F0(Entity* entity);             // 0x822BA5F0, drops its path once it has strayed
void avatar_util_helper_8221C8F8(Entity_758* part);           // 0x8221C8F8, the same for a body's
// The corners of the body's box about its middle, turned as it is; false without a body.
int32_t avatar_util_8234A438(const Entity_758* part, Vec4* corners, Vec4* middle); // 0x8234A438
void avatar_util_helper_8234A748(const Vec4& centre, const Vec4& half, const Matrix44& matrix,
                                 Vec4* out); // 0x8234A748, a box's eight corners
