#pragma once

#include <cstdint>

#include "core/asset_id.h"

struct ModelInstance;
struct WorldNavigation;
struct NavigationSetup;
struct PathEnginePosition;
struct GameWorld;
class PathEngineRootInterface;
class PathEngineContext;
class PathEngineShape;

// vtable 0x8211E53C: the error handler PathEngine_Get gives PathEngine.
class PathErrorHandler
{
public:
    virtual ~PathErrorHandler() = default; // shares 0x826CEFE8
    virtual int32_t vf1(const char* type, const char* description, const char* const* attributes); // 0x8236E9B8
};
extern PathErrorHandler g_pathErrorHandler;
extern PathEngineRootInterface* g_pathEngine; // made on first use

PathEngineRootInterface* PathEngine_Get(); // 0x8225BFD8
void PathShapes_CreateFromRadii(NavigationSetup* setup, const float* radii); // 0x8236EFC0
void UsesStr_pathengine_shapes_helper_8236DF68(PathEngineContext* context, const float* costs); // 0x8236DF68
void Level_util_8236E8D8(NavigationSetup* setup); // 0x8236E8D8, destroys it
uint8_t* UsesStr_partitionTranslationTo3D_helper(const AssetId* id, const char** format,
                                                 int32_t* size); // 0x822D7D00
PathEngineShape* avatar_NewRotatedPathShape(const int32_t* record, float angle, float scale, int32_t* centreX,
                                           int32_t* centreY); // 0x822361E8
bool avatar_util_8236E628(const NavigationSetup* setup, PathEnginePosition* position, int32_t offsetX, int32_t offsetY,
                          float height); // 0x8236E628
bool PathMesh_HasMeshAsset(WorldNavigation* mesh);          // 0x82396E10
int32_t PathMesh_LoadWithPreprocess(WorldNavigation* mesh); // 0x82396EB8
int32_t PathMesh_LoadFromBuffer(WorldNavigation* mesh, const AssetId* id); // 0x82396D08
void UsesStr_pathengine_shapes_helper(WorldNavigation* mesh);    // 0x82396668
void PathMesh_Init(WorldNavigation* mesh, GameWorld* world); // 0x82396070
// Loads the "contexttable" costs and readies the world's path job; mesh is the world's navigation.
void WorldContexts_Init(WorldNavigation* mesh, GameWorld* world);                 // 0x82395F38
void WorldContexts_LoadContext(WorldNavigation* mesh, const AssetId* id, int32_t index); // 0x823965F0
void World_StepState_helper_82396970(WorldNavigation* mesh, ModelInstance* instance); // 0x82396970
void World_StepState_helper_82396898(WorldNavigation* mesh); // 0x82396898
void World_StepState_helper_82396280(WorldNavigation* mesh); // 0x82396280
// Takes an item out of the mesh's findQueries or stepQueries list, by its kind.
void entityMindHuman_util_82271870(WorldNavigation* mesh, struct PathQueryBase* item, int32_t renumber); // 0x82271870
void Level_Destroy_helper_82396178(WorldNavigation* mesh); // 0x82396178
