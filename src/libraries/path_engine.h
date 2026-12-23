#pragma once

#include <cstdint>

// PathEngine, the pathfinding library the game was linked with: what the game calls of it, not decompiled code.
// The Xbox's calls through its interfaces' vtables are functions here, named by their slot.

class PathEngineAgent;
class PathEngineContext;
class PathEngineMesh;
class PathEngineObstacleSet;
class PathEngineRootInterface;
class PathEngineShape;
class PathQueryCallback;

struct PathEnginePosition // a position on a mesh: two coordinates and a cell, -1 for none
{
    int32_t x;    // 0x00
    int32_t y;    // 0x04
    int32_t cell; // 0x08
};

// The root interface, which PathEngine_Get makes.
PathEngineRootInterface* PathEngine_InitialiseAndObtainRootInterface(void* errorHandler); // 0x82BC7F80
void Level_Destroy_helper_82BC8000(); // 0x82BC8000, frees what the root was made with
PathEngineShape* PathEngineRootInterface_vf8(PathEngineRootInterface* root, int32_t count,
                                            const int32_t* coords); // vf8, a new shape from x,y pairs
// vf9: a mesh from a buffer in the format ("tok" or "xml"), with null-ended name and value pairs.
PathEngineMesh* PathEngineRootInterface_vf9(PathEngineRootInterface* root, const char* format, const uint8_t* data,
                                               int32_t size, const char* const* attributes);
void PathEngineRootInterface_vf15(PathEngineRootInterface* root, uint32_t seed); // vf15
// vf16 and vf17: whether a collision and a pathfind preprocess block can be loaded.
bool PathEngineRootInterface_vf16(PathEngineRootInterface* root, const uint8_t* data, int32_t size);
bool PathEngineRootInterface_vf17(PathEngineRootInterface* root, const uint8_t* data, int32_t size);
void PathEngineRootInterface_vf18(PathEngineRootInterface* root); // vf18

// The mesh a world's NavigationSetup holds.
void PathEngineMesh_vf0(PathEngineMesh* mesh); // vf0, destroys it
PathEnginePosition PathEngineMesh_vf18(PathEngineMesh* mesh, const int32_t* point); // vf18
PathEnginePosition PathEngineMesh_vf20(PathEngineMesh* mesh, const int32_t* point, int32_t horizontal,
                                      int32_t vertical); // vf20, the position nearest a point within the ranges
// vf27: the nearest free position within the distance.
PathEnginePosition PathEngineMesh_vf27(PathEngineMesh* mesh, PathEngineContext* context,
                                      const PathEnginePosition* position, int32_t distance, int32_t maxTries);
PathEnginePosition PathEngineMesh_vf28(PathEngineMesh* mesh, PathEngineContext* context, const PathEnginePosition* centre,
                                      const int32_t* corners, int32_t maxTries); // vf28; corners are 4 pairs
float PathEngineMesh_vf31(PathEngineMesh* mesh, const PathEnginePosition* position); // vf31, a height
void PathEngineMesh_vf35(PathEngineMesh* mesh, PathEngineContext* context);          // vf35
int32_t PathEngineMesh_vf38(PathEngineMesh* mesh, const PathEnginePosition* position); // vf38, adds an end point
int32_t PathEngineMesh_vf39(PathEngineMesh* mesh, int32_t from, int32_t to,
                               int32_t penalty); // vf39, adds a connection between two end points
int32_t PathEngineMesh_vf40(PathEngineMesh* mesh);                           // vf40, the end point count
PathEnginePosition PathEngineMesh_vf41(PathEngineMesh* mesh, int32_t index); // vf41, an end point
int32_t PathEngineMesh_vf42(PathEngineMesh* mesh);                           // vf42, the connection count
void PathEngineMesh_vf43(PathEngineMesh* mesh, int32_t index, int32_t* from, int32_t* to,
                            int32_t* penalty); // vf43, a connection's end points and penalty
void PathEngineMesh_vf45(PathEngineMesh* mesh, PathEngineShape* shape, int32_t unk); // vf45
void PathEngineMesh_vf46(PathEngineMesh* mesh, PathEngineShape* shape, int32_t unk); // vf46
void PathEngineMesh_vf49(PathEngineMesh* mesh);                            // vf49
uint8_t PathEngineMesh_vf50(PathEngineMesh* mesh, PathEngineShape* shape); // vf50, 1 when ready
uint8_t PathEngineMesh_vf51(PathEngineMesh* mesh, PathEngineShape* shape); // vf51, likewise
// vf54 and vf55: load a shape's two preprocess blocks from the mesh asset.
void PathEngineMesh_vf54(PathEngineMesh* mesh, PathEngineShape* shape, const uint8_t* data, int32_t size);
void PathEngineMesh_vf55(PathEngineMesh* mesh, PathEngineShape* shape, const uint8_t* data, int32_t size);
PathEngineAgent* PathEngineMesh_vf56(PathEngineMesh* mesh, PathEngineShape* shape,
                                         const PathEnginePosition* position); // vf56, places an agent
PathEngineContext* PathEngineMesh_vf57(PathEngineMesh* mesh);     // vf57, a new context
PathEngineObstacleSet* PathEngineMesh_vf58(PathEngineMesh* mesh); // vf58, a new obstacle set
PathEnginePosition PathEngineMesh_vf63(PathEngineMesh* mesh, PathEngineShape* shape, PathEngineContext* context,
                                      const PathEnginePosition* position, int32_t maxDistance); // vf63
uint8_t PathEngineMesh_vf89(PathEngineMesh* mesh, PathEngineContext* context,
                               const PathEnginePosition* position); // vf89, whether something is in the way

void PathEngineShape_vf0(PathEngineShape* shape); // vf0, destroys it

// A context: the agents and the obstacle sets a query takes into account.
void PathEngineContext_vf0(PathEngineContext* context);                                  // vf0, destroys it
void PathEngineContext_vf1(PathEngineContext* context, PathEngineAgent* agent);          // vf1, adds an agent
void PathEngineContext_vf2(PathEngineContext* context, PathEngineAgent* agent);          // vf2, removes it
int32_t PathEngineContext_vf3(PathEngineContext* context);                               // vf3, the agent count
PathEngineAgent* PathEngineContext_vf4(PathEngineContext* context, int32_t index);       // vf4
void PathEngineContext_vf6(PathEngineContext* context, PathEngineObstacleSet* set);      // vf6, adds a set
void PathEngineContext_vf7(PathEngineContext* context, PathEngineObstacleSet* set);      // vf7, removes it
int32_t PathEngineContext_vf8(PathEngineContext* context);                               // vf8, the set count
PathEngineObstacleSet* PathEngineContext_vf9(PathEngineContext* context, int32_t index); // vf9
void PathEngineContext_vf11(PathEngineContext* context, PathEngineShape* shape);         // vf11
void PathEngineContext_vf12(PathEngineContext* context, int32_t index, float cost);      // vf12
void PathEngineContext_vf14(PathEngineContext* context, const int32_t* bounds);          // vf14
void PathEngineContext_vf15(PathEngineContext* context);                                 // vf15, clears them
void PathEngineContext_vf16(PathEngineContext* context, int32_t value, int32_t penalty); // vf16

void PathEngineObstacleSet_vf0(PathEngineObstacleSet* set);                         // vf0, destroys it
void PathEngineObstacleSet_vf1(PathEngineObstacleSet* set, PathEngineAgent* agent); // vf1, adds an agent
void PathEngineObstacleSet_vf2(PathEngineObstacleSet* set, PathEngineAgent* agent); // vf2, removes it
bool PathEngineObstacleSet_vf5(PathEngineObstacleSet* set, PathEngineAgent* agent); // vf5, holds it

// An agent: a shape placed on the mesh.
void PathEngineAgent_vf0(PathEngineAgent* agent); // vf0, destroys it
// vf2: what the agent was placed with, which the caller destroys through its vf0.
void* PathEngineAgent_vf2(PathEngineAgent* agent);
void Unknown15Object_vf0(void* object);                                               // vf0 of what vf2 returns
void PathEngineAgent_vf3(PathEngineAgent* agent, void* userData);                     // vf3
PathEnginePosition PathEngineAgent_vf5(PathEngineAgent* agent);                       // vf5, where it is
void PathEngineAgent_vf6(PathEngineAgent* agent, const PathEnginePosition* position); // vf6, moves it there
uint8_t PathEngineAgent_vf9(PathEngineAgent* agent, PathEngineContext* context,
                             const PathEnginePosition* position); // vf9, whether it can't get there

// Its paths, as the path queries of core/jobs.h ask for them.
void* PathEngineAgent_vf16(PathEngineAgent* agent, PathEngineContext* context, const int32_t* target); // vf16
void* PathEngineAgent_vf17(PathEngineAgent* agent, PathEngineContext* context, const int32_t* target,
                            PathQueryCallback* callback); // vf17
void* PathEngineAgent_vf18(PathEngineAgent* agent, PathEngineContext* context, const int32_t* awayFrom,
                            int32_t distance); // vf18
void* PathEngineAgent_vf19(PathEngineAgent* agent, PathEngineContext* context, const int32_t* awayFrom,
                            int32_t distance, PathQueryCallback* callback); // vf19
void* PathEngineAgent_vf20(PathEngineAgent* agent, void* path, float distance,
                            PathEngineContext* context); // vf20, moves it along
void* PathEngineAgent_vf22(PathEngineAgent* agent, void* path, PathEngineContext* context, int32_t headingX,
                            int32_t headingY, int32_t sections, float firstTurnRatio,
                            float secondTurnRatio); // vf22, a curved copy

void PathEnginePath_vf0(void* path);                              // vf0, destroys it
int32_t PathEnginePath_vf1(void* path);                           // vf1, its point count
PathEnginePosition PathEnginePath_vf2(void* path, int32_t index); // vf2, a point
int32_t PathEnginePath_vf3(void* path, int32_t index);            // vf3, the connection from a point, or -1
