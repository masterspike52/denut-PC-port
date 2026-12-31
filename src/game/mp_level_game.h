#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

struct WorldLevel;
struct GameWorld;

// The level multiplayer game's queries; the Xbox hands them the level's 0x1B60.
void LevelGame_GetSideInfo(const WorldLevel* level, int32_t side, int32_t* score, int32_t* place,
                                uint32_t* colour, char16_t* name, size_t nameSize); // 0x824FEB30
// The entity is an online player's GetEntity or its offline entity; xuid is 0 when the player has none to show.
void LevelGame_GetPlayerInfo(const WorldLevel* level, int32_t value, bool* valid, bool* local,
                                uintptr_t* entity, int32_t* score, int32_t* medal, uint32_t* place, int32_t* side,
                                int32_t* colour, char16_t* name, size_t nameSize, uint64_t* xuid); // 0x824FE7C8

struct Profile;
using AssetId = uint32_t;
// Set the player's flag, or with no player every value's, and keep it as the last; objective kinds 3 and 30 use them.
void LevelGame_LockPlayerControls(WorldLevel* level, Profile* player, uint8_t value); // 0x824FF0A8
void LevelGame_SetFlightBlocked(WorldLevel* level, Profile* player, uint8_t value); // 0x824FF118
// The game's start and its parts; the Xbox hands them the level's 0x1B60 too.
void LevelGame_Start(WorldLevel* level, const AssetId* id, int32_t showStart);        // 0x824FDC38
void LevelGame_ConfirmPlayerVehicle(WorldLevel* level, const AssetId* id, Profile* player); // 0x824FE248
void LevelGame_Init(WorldLevel* level, GameWorld* world);                  // 0x824FC550
struct WorldMessage;
void LevelGame_HandleMessage(WorldLevel* level, const WorldMessage* message); // 0x824FE3E0
void LevelGame_SetUpOnlinePlayers(WorldLevel* level);                     // 0x824B1740
void LevelGame_AddStillCameras(WorldLevel* level);                      // 0x82508050
void LevelGame_StepWaitForPlayersReady(WorldLevel* level);                             // 0x824FFEB8, state 1
void LevelGame_SetUpObjectiveGroup(WorldLevel* level, uint32_t index, int32_t id); // 0x824FFB80
void LevelGame_CreateGroupLinks(WorldLevel* level);                             // 0x824FFD58
void LevelGame_TearDown(WorldLevel* level); // 0x824FF978, the game's teardown, from state 23 and others
void LevelGame_StepResultDialog(WorldLevel* level); // 0x82503C70, state 16
// Ends the round: isQuitting sets queuesEndDialog online-off, respawn sets respawnsVehicles; LevelGame_Clear clears the
// game away.
void LevelGame_Abandon(WorldLevel* level, int32_t isQuitting, int32_t respawn); // 0x824FE2C8
void LevelGame_Clear(WorldLevel* level, int32_t restoreEntities);                                // 0x824FF2F0
// Lets the game's objects and scenes go before the level is freed.
void LevelGame_Destroy(WorldLevel* level, struct GameWorld* world);           // 0x824FC790
// State 23: the online game's results, stamped with the party clock.
void LevelGame_RecordOnlineResults(WorldLevel* level); // 0x82508B48
struct Entity;
struct Vec4;
void LevelGame_RespawnPlayersVehicle(WorldLevel* level, Entity* entity, Profile* player,
                                                      const Vec4* position); // 0x82509368

// State 6 and its parts; the Xbox hands them the level's 0x1B60 too.
struct Entity;
struct LevelElementCompetitorSpawn;
struct GameWorld;
struct Vec4;
class MultiplayerObject;
void LevelGame_SpawnPlayerVehicles(WorldLevel* level, bool placeEntities); // 0x824FCFD0, state 6
bool LevelGame_IsSpawnOfOnlinePlayer(GameWorld* world, Profile* player, const LevelElementCompetitorSpawn* element,
                                     MultiplayerObject** found); // 0x82549318
Entity* LevelGame_SpawnVehicle(WorldLevel* level, Profile* player, const AssetId* blueprint,
                                        bool hasEntity, const Vec4* position, const Vec4* rotation, Entity* rider,
                                        Entity* thirdRider, Entity* secondRider, int32_t gameRef, uint8_t unk6, int32_t unk7,
                                        uint16_t elementId); // 0x82500D98
void LevelGame_PlacePlayer(WorldLevel* level, Entity* entity, uint32_t value, Entity* vehicle,
                                     const Vec4* position, const float* angles, uint16_t elementId); // 0x82500B28
// Holds the vehicle at the position, turned by the three angles, through its fields from 0x580.
void Vehicle_HoldAt(Entity* vehicle, const Vec4& position, const float* angles); // 0x82500FC8

// The game's group resets; the Xbox hands them the level's 0x1B60 too.
void LevelGame_RespawnResetTypes(WorldLevel* level);                             // 0x825096F0
void LevelGame_InitialiseObjects(WorldLevel* level);                             // 0x824FCA88
void LevelGame_StepInitialiseObjects(WorldLevel* level);                           // 0x82500900, state 7
void LevelGame_RestoreLevelObjects(WorldLevel* level, bool force, bool reset); // 0x824FCBB8
void LevelGame_AddObjectIndicators(WorldLevel* level);                             // 0x825026D8

// State 14 and the game's end; the Xbox hands them the level's 0x1B60 too.
extern int32_t g_hasNewProgress; // set once a finished game has set its progress flag
void LevelGame_OnResultCountdownDone(GameWorld* context, Profile* player); // 0x825038F0
void LevelGame_ShowResultCountdown(Profile* player, bool first, WorldLevel* level, int32_t medal, bool byScore,
                                const char* name, int32_t unk2, float value); // 0x825536E0
void LevelGame_SaveBestResult(WorldLevel* level, Profile* player);          // 0x824FF188
void LevelGame_FinishPlayer(WorldLevel* level, Profile* player, uint32_t place,
                                uint32_t slot); // 0x82508290
int LevelGame_ComparePlaceEntries(const void* a, const void* b);  // 0x82509040
void LevelGame_RankPlayers(WorldLevel* level); // 0x82509188
void LevelGame_StepGiveResults(WorldLevel* level); // 0x82503568, state 14

// State 11 and the group starts; the Xbox hands them the level's 0x1B60 too, and the callbacks it as their context.
struct ObjectiveGroup;
void LevelGame_SumGroupScores(WorldLevel* level, ObjectiveGroup* group); // 0x82509570
void LevelGame_StartNextGroup(WorldLevel* level, ObjectiveGroup* group); // 0x82501638
void LevelGame_OnGroupCountdownDone(GameWorld* context, Profile* player);   // 0x82502A90
void LevelGame_OnStartCountdownDone(GameWorld* context, Profile* player); // 0x82502940
void LevelGame_ShowScoreTime(WorldLevel* level, Profile* player); // 0x825022E0
void LevelGame_StepBeginStartCountdown(WorldLevel* level);                // 0x82501D98, state 11

// State 13 and its parts; the Xbox hands them the level's 0x1B60 too.
struct ObjectiveGroupLink;
bool LevelGame_UpdatePlayerTotals(WorldLevel* level, Profile* player); // 0x82508988
bool LevelGame_IsGameEndingResult(WorldLevel* level, int32_t result); // 0x825088E0
void LevelGame_SetGroupResult(WorldLevel* level, Profile* player, int32_t groupId, int32_t result,
                                       bool last); // 0x82508168
int32_t LevelGame_CombineResults(uint32_t value, uint32_t mode, int32_t current); // 0x82501CD0
void LevelGame_StepObjectives(WorldLevel* level, ObjectiveGroup* group, float dt); // 0x82504A98
void LevelGame_StepGroup(WorldLevel* level, ObjectiveGroup* group,
                                const ObjectiveGroupLink* follow, float dt); // 0x82501B48
void LevelGame_UpdatePauseAndRewind(WorldLevel* level);                        // 0x82503F78
void LevelGame_AdvanceClock(WorldLevel* level, float dt, float extra, float* counter); // 0x825094C8
void LevelGame_SetResultsByScore(WorldLevel* level);                  // 0x82503220
bool LevelGame_StepClocks(WorldLevel* level, float dt);        // 0x825040D0
void LevelGame_UpdateMedal(WorldLevel* level, Profile* player); // 0x82503318, the medal
void LevelGame_StepPlaying(WorldLevel* level);                  // 0x82502B68, state 13

// State 18 and its parts, online; the Xbox hands them the level's 0x1B60 too, and the callback it as its context.
extern int32_t g_finishTimeLimit;                                              // 0x82E1BF3C
void LevelGame_OnEndCountdownDone(GameWorld* context, Profile* player); // 0x82503930
void LevelGame_ShowEndCountdown(Profile* player, WorldLevel* level);    // 0x82553A08
int32_t LevelGame_GetPlayerScore(const WorldLevel* level, Profile* player);    // 0x825043B0
bool LevelGame_UpdateRoundTime(WorldLevel* level, ObjectiveGroup* group); // 0x82504298
bool LevelGame_IsPlayerAhead(WorldLevel* level, Profile* a, Profile* b);   // 0x82504418
bool LevelGame_IsPlayerAheadInResults(WorldLevel* level, uint32_t a, uint32_t b); // 0x82504728
bool LevelGame_IsSideAheadInResults(WorldLevel* level, uint32_t a, uint32_t b); // 0x82504A10
bool LevelGame_IsSideAhead(WorldLevel* level, uint32_t a, uint32_t b); // 0x82504840
void LevelGame_EndPlayersRound(WorldLevel* level, Profile* player, bool last); // 0x82507E20
void LevelGame_EndRound(WorldLevel* level, const std::vector<uint32_t>& players,
                                const std::vector<uint32_t>& sides); // 0x82506208
void LevelGame_UpdateFinishPositions(WorldLevel* level, const std::vector<uint32_t>& players,
                                          uint64_t now); // 0x82506320
void LevelGame_UpdateScoreScenes(WorldLevel* level, ObjectiveGroup* group,
                                   const std::vector<uint32_t>& players, const std::vector<uint32_t>& sides,
                                   bool force); // 0x82506808
void LevelGame_StepPlayingOnline(WorldLevel* level); // 0x82504EC8, state 18
