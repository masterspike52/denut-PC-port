#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

struct WorldLevel;
struct GameWorld;

// The level multiplayer game's queries; the Xbox hands them the level's 0x1B60.
void WorldHook4_shared_824FEB30(const WorldLevel* level, int32_t side, int32_t* score, int32_t* place,
                                uint32_t* colour, char16_t* name, size_t nameSize); // 0x824FEB30
// The entity is a player's online vf18 value or its offline entity; xuid is 0 when the player has none to show.
void WorldHook4_shared_824FE7C8(const WorldLevel* level, int32_t value, bool* valid, bool* local,
                                uintptr_t* entity, int32_t* score, int32_t* medal, uint32_t* place, int32_t* side,
                                int32_t* colour, char16_t* name, size_t nameSize, uint64_t* xuid); // 0x824FE7C8

struct Profile;
using AssetId = uint32_t;
// Set the player's flag, or with no player every value's, and keep it as the last; objective kinds 3 and 30 use them.
void Unreferenced_shared_824FF0A8(WorldLevel* level, Profile* player, uint8_t value); // 0x824FF0A8
void Unreferenced_shared_824FF118(WorldLevel* level, Profile* player, uint8_t value); // 0x824FF118
// The game's start and its parts; the Xbox hands them the level's 0x1B60 too.
void ScriptCommand_util_824FDC38(WorldLevel* level, const AssetId* id, int32_t showStart);        // 0x824FDC38
void Class82159A48_util_824FE248(WorldLevel* level, const AssetId* id, Profile* player); // 0x824FE248
void UsesStr_challenge_sfx(WorldLevel* level, GameWorld* world);                  // 0x824FC550
struct WorldMessage;
void WorldHook1_callback_helper_824FE3E0(WorldLevel* level, const WorldMessage* message); // 0x824FE3E0
void ScriptCommand_util_helper_824B1740(WorldLevel* level);                     // 0x824B1740
void UsesStr_MP_Challenge_Still_Camera(WorldLevel* level);                      // 0x82508050
void WorldHook4_helper_824FFEB8(WorldLevel* level);                             // 0x824FFEB8, state 1
void WorldHook4_helper_824FFB80(WorldLevel* level, uint32_t index, int32_t id); // 0x824FFB80
void WorldHook4_helper_824FFD58(WorldLevel* level);                             // 0x824FFD58
void WorldHook4_util_824FF978(WorldLevel* level); // 0x824FF978, state 23: the game's teardown
void WorldHook4_helper_82503C70(WorldLevel* level); // 0x82503C70, state 16
// Ends the round: isQuitting sets queuesEndDialog online-off, respawn sets respawnsVehicles; WorldHook2_util clears the
// game away.
void Class82159A48_util_824FE2C8(WorldLevel* level, int32_t isQuitting, int32_t respawn); // 0x824FE2C8
void WorldHook2_util(WorldLevel* level, int32_t restoreEntities);                                // 0x824FF2F0
// Lets the game's objects and scenes go before the level is freed.
void WorldHook2_helper(WorldLevel* level, struct GameWorld* world);           // 0x824FC790
// State 23: the online game's results, stamped with the party clock.
void WorldHook4_helper_82508B48(WorldLevel* level); // 0x82508B48
struct Entity;
struct Vec4;
void UsesStr_aid_challenge_banjox_spiralmountain_act2(WorldLevel* level, Entity* entity, Profile* player,
                                                      const Vec4* position); // 0x82509368

// State 6 and its parts; the Xbox hands them the level's 0x1B60 too.
struct Entity;
struct LevelElement21;
struct GameWorld;
struct Vec4;
class MultiplayerObject;
void WorldHook4_util_824FCFD0(WorldLevel* level, bool placeEntities); // 0x824FCFD0, state 6
bool WorldHook4_util_helper_82549318(GameWorld* world, Profile* player, const LevelElement21* element,
                                     MultiplayerObject** found); // 0x82549318
Entity* WorldHook4_util_helper_82500D98(WorldLevel* level, Profile* player, const AssetId* blueprint,
                                        bool hasEntity, const Vec4* position, const Vec4* rotation, Entity* rider,
                                        Entity* thirdRider, Entity* secondRider, int32_t elementMask, uint8_t unk6, int32_t unk7,
                                        uint16_t elementId); // 0x82500D98
void WorldHook4_util_helper_82500B28(WorldLevel* level, Entity* entity, uint32_t value, Entity* vehicle,
                                     const Vec4* position, const float* angles, uint16_t elementId); // 0x82500B28
// Holds the vehicle at the position, turned by the three angles, through its fields from 0x580.
void WorldHook4_util_82500FC8(Entity* vehicle, const Vec4& position, const float* angles); // 0x82500FC8

// The game's group resets; the Xbox hands them the level's 0x1B60 too.
void WorldHook4_util_825096F0(WorldLevel* level);                             // 0x825096F0
void WorldHook4_util_824FCA88(WorldLevel* level);                             // 0x824FCA88
void WorldHook4_helper_82500900(WorldLevel* level);                           // 0x82500900, state 7
void Unreferenced_helper_824FCBB8(WorldLevel* level, bool force, bool reset); // 0x824FCBB8
void WorldHook4_util_825026D8(WorldLevel* level);                             // 0x825026D8

// State 14 and the game's end; the Xbox hands them the level's 0x1B60 too.
extern int32_t g_hasNewProgress; // set once a finished game has set its progress flag
void WorldHook4_callback_825038F0(GameWorld* context, Profile* player); // 0x825038F0
void WorldHook4_helper_825536E0(Profile* player, bool first, WorldLevel* level, int32_t medal, bool byScore,
                                const char* name, int32_t unk2, float value); // 0x825536E0
void WorldHook4_helper_824FF188(WorldLevel* level, Profile* player);          // 0x824FF188
void WorldHook4_helper_82508290(WorldLevel* level, Profile* player, uint32_t place,
                                uint32_t slot); // 0x82508290
int WorldHook4_helper_82509040(const void* a, const void* b);  // 0x82509040
void WorldHook4_helper_82509188(WorldLevel* level); // 0x82509188
void WorldHook4_helper_82503568(WorldLevel* level); // 0x82503568, state 14

// State 11 and the group starts; the Xbox hands them the level's 0x1B60 too, and the callbacks it as their context.
struct ObjectiveGroup;
void WorldHook4_shared_helper_82509570(WorldLevel* level, ObjectiveGroup* group); // 0x82509570
void WorldHook4_shared_82501638(WorldLevel* level, ObjectiveGroup* group); // 0x82501638
void WorldHook4_shared_callback(GameWorld* context, Profile* player);   // 0x82502A90
void WorldHook4_callback_82502940(GameWorld* context, Profile* player); // 0x82502940
void WorldHook4_util_825022E0(WorldLevel* level, Profile* player); // 0x825022E0
void WorldHook4_helper_82501D98(WorldLevel* level);                // 0x82501D98, state 11

// State 13 and its parts; the Xbox hands them the level's 0x1B60 too.
struct ObjectiveGroupLink;
bool WorldHook4_shared_82508988(WorldLevel* level, Profile* player); // 0x82508988
bool WorldHook4_shared_helper_825088E0(WorldLevel* level, int32_t result); // 0x825088E0
void WorldHook4_shared_helper_82508168(WorldLevel* level, Profile* player, int32_t groupId, int32_t result,
                                       bool last); // 0x82508168
int32_t WorldHook4_shared_82501CD0(uint32_t value, uint32_t mode, int32_t current); // 0x82501CD0
void WorldHook4_shared_82504A98(WorldLevel* level, ObjectiveGroup* group, float dt); // 0x82504A98
void WorldHook4_helper_82501B48(WorldLevel* level, ObjectiveGroup* group,
                                const ObjectiveGroupLink* follow, float dt); // 0x82501B48
void WorldHook4_shared_82503F78(WorldLevel* level);                        // 0x82503F78
void WorldHook4_helper_825094C8(WorldLevel* level, float dt, float extra, float* counter); // 0x825094C8
void WorldHook4_helper_82503220(WorldLevel* level);                  // 0x82503220
bool WorldHook4_helper_825040D0(WorldLevel* level, float dt);        // 0x825040D0
void WorldHook4_helper_82503318(WorldLevel* level, Profile* player); // 0x82503318, the medal
void WorldHook4_helper_82502B68(WorldLevel* level);                  // 0x82502B68, state 13

// State 18 and its parts, online; the Xbox hands them the level's 0x1B60 too, and the callback it as its context.
extern int32_t g_finishTimeLimit;                                              // 0x82E1BF3C
void WorldHook4_shared_callback_82503930(GameWorld* context, Profile* player); // 0x82503930
void WorldHook4_shared_helper_82553A08(Profile* player, WorldLevel* level);    // 0x82553A08
int32_t WorldHook4_util_825043B0(const WorldLevel* level, Profile* player);    // 0x825043B0
bool WorldHook4_helper_82504298(WorldLevel* level, ObjectiveGroup* group); // 0x82504298
bool WorldHook4_shared_82504418(WorldLevel* level, Profile* a, Profile* b);   // 0x82504418
bool WorldHook4_shared_82504728(WorldLevel* level, uint32_t a, uint32_t b); // 0x82504728
bool WorldHook4_shared_82504A10(WorldLevel* level, uint32_t a, uint32_t b); // 0x82504A10
bool WorldHook4_shared_82504840(WorldLevel* level, uint32_t a, uint32_t b); // 0x82504840
void WorldHook4_shared_82507E20(WorldLevel* level, Profile* player, bool last); // 0x82507E20
void WorldHook4_helper_82506208(WorldLevel* level, const std::vector<uint32_t>& players,
                                const std::vector<uint32_t>& sides); // 0x82506208
void UsesStr_dialog_timerunningout_helper(WorldLevel* level, const std::vector<uint32_t>& players,
                                          uint64_t now); // 0x82506320
void UsesStr_dialog_timerunningout(WorldLevel* level, ObjectiveGroup* group,
                                   const std::vector<uint32_t>& players, const std::vector<uint32_t>& sides,
                                   bool force); // 0x82506808
void WorldHook4_helper_82504EC8(WorldLevel* level); // 0x82504EC8, state 18
