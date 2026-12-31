#pragma once

#include <cstdint>

#include "core/asset_id.h"

struct Entity;
struct Profile;
struct GameWorld;
struct EntityGroupPauses;
struct WorldTypeSettings;
struct ChallengeStartPlace;
struct Vec4;

ChallengeStartPlace* WorldTypeSettings_FindChallengeStartPlace(WorldTypeSettings* block, const AssetId* id); // 0x82383D88
void EntityGroupPauses_HoldOrRelease(EntityGroupPauses* block, uint32_t groups, int32_t lower); // 0x82383B88
void EntityGroupPauses_SendToGroups(EntityGroupPauses* block, void* message, const int32_t* groups); // 0x82383CB0
Entity* World_GetLocalPlayerActor(GameWorld* world); // 0x821F4D38
void Entity_MoveToPosition(Entity* entity, const Vec4* position, const float* angles, int32_t movesResetPlace,
                          int32_t cameraGroup); // 0x821D23E0, null angles: the entity's own
// Sends the entity message 46 with a velocity and turn rate; null angles are the entity's own.
void Entity_MoveToPositionWithVelocity(Entity* entity, const Vec4* position, const float* angles, const Vec4* velocity,
                              const Vec4* turn, int32_t keepsCameraGroup); // 0x822B0B20
void FinishedGame_OnResultsClosed(GameWorld* world, Profile* player); // 0x823D5288
struct WorldLevel;
void WorldLevel_EndGameAndGivePrize(WorldLevel* level); // 0x82503A28, state 21; the Xbox hands level + 0x1B60
void IngameView_ShowFinishedGameResults(Profile* player, GameWorld* world, int32_t rating, int32_t isScore,
                                 const void* nameKey, int32_t unk4, const uint32_t* replayGame,
                                 float result); // 0x825537B8; the Xbox r6 slot is unused
// Replaces the player's countdown with the style 3 one, which calls back with the context and player.
using CountdownCallback = void (*)(GameWorld* context, Profile* player);
void IngameView_ShowStartCountdown(Profile* player, CountdownCallback callback, void* context); // 0x82553630
void Entity_ArriveForPendingChallenge(Entity* entity); // 0x82543038
// An autobegin list entry: a challenge, the scene it starts in and a third word the pending level load takes too.
struct ChallengeAutobeginEntry
{
    AssetId challenge; // 0x00
    AssetId scene;     // 0x04
    uint32_t unk08; // 0x08
};
// 0x823E95A0. The list's entry for the challenge, or null; the list's size gives its count.
const ChallengeAutobeginEntry* ChallengeAutobeginList_FindEntry(const void* list, const AssetId* challenge);
// Starts the challenge as the autobegin lists give it: in this world from the first player's avatar, else by loading
// its scene. With g_loadedDlcCount above 0 the DLC list is tried too.
bool ChallengeAutobeginList_StartChallenge(const AssetId* challenge, GameWorld* world); // 0x825431A8
void WorldLevel_OnSceneBegun(intptr_t arg);          // 0x824F23D8, callback 3
